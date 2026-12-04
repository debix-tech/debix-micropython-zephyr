/*
 * MicroPython on i.MX8MP M7 - RPMsg console transport
 *
 * Exposes an RPMsg endpoint ("rpmsg-virtual-tty-channel-1") in addition to
 * the UART4 console.  On the Linux side the kernel rpmsg_tty driver creates
 * /dev/ttyRPMSG1024, and that tty's byte stream is wired to the MicroPython
 * stdin/stdout, so
 *     mpremote connect /dev/ttyRPMSG1024 ...
 * works without a physical UART connection.
 *
 * The initialization sequence follows NXP's openamp_rsc_table sample
 * (zephyr/samples/subsys/ipc/openamp_rsc_table/src/main_remote.c).
 */

#include "py/mpconfig.h"

#if defined(CONFIG_OPENAMP)

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/ipm.h>

#include <openamp/open_amp.h>
#include <metal/sys.h>
#include <metal/io.h>
#include <resource_table.h>
#include <addr_translation.h>

#include "rpmsg_tty.h"

#define SHM_NODE         DT_CHOSEN(zephyr_ipc_shm)
#define SHM_START_ADDR   DT_REG_ADDR(SHM_NODE)
#define SHM_SIZE         DT_REG_SIZE(SHM_NODE)

#define IPM_SEND(dev, w, id, d, s) ipm_send(dev, w, id, d, s)

#define RPMSG_THREAD_STACK 4096
#define RPMSG_THREAD_PRIO  K_PRIO_PREEMPT(8)

/* Endpoint name: Linux rpmsg_tty driver binds this name */
#define RPMSG_TTY_NAME "rpmsg-virtual-tty-channel-1"

/* RX ring buffer: rpmsg callback -> MicroPython stdin */
#define RX_RING_SIZE 2048

static const struct device *const ipm_handle = DEVICE_DT_GET(DT_CHOSEN(zephyr_ipc));

static struct metal_io_region shm_io_data;
static struct metal_io_region rsc_io_data;
static metal_phys_addr_t shm_physmap = SHM_START_ADDR;
static metal_phys_addr_t rsc_tab_physmap;

static struct rpmsg_virtio_device rvdev;
static struct rpmsg_device *rpdev;
static struct rpmsg_endpoint tty_ept;

static void *rsc_table;
static int rsc_size;

static volatile bool tty_ready;

static uint8_t rx_ring[RX_RING_SIZE];
static volatile uint32_t rx_head;
static volatile uint32_t rx_tail;
/* Drop incoming bytes while set: used to swallow stale data that the shared
 * vring still holds from a previous session. */
static volatile bool rx_discard;

static K_SEM_DEFINE(ipm_sem, 0, 1);

K_THREAD_STACK_DEFINE(rpmsg_stack, RPMSG_THREAD_STACK);
static struct k_thread rpmsg_thread_data;

static int rpmsg_tty_cb(struct rpmsg_endpoint *ept, void *data, size_t len,
                        uint32_t src, void *priv)
{
    ARG_UNUSED(ept);
    ARG_UNUSED(src);
    ARG_UNUSED(priv);

    const uint8_t *p = data;

    if (rx_discard) {
        return RPMSG_SUCCESS;
    }

    for (size_t i = 0; i < len; i++) {
        uint32_t next = (rx_head + 1) % RX_RING_SIZE;
        if (next == rx_tail) {
            /* ring full: drop the rest, we must return and free the buffer */
            break;
        }
        rx_ring[rx_head] = p[i];
        rx_head = next;
    }

    return RPMSG_SUCCESS;
}

static void platform_ipm_callback(const struct device *dev, void *context,
                                  uint32_t id, volatile void *data)
{
    ARG_UNUSED(dev);
    ARG_UNUSED(context);
    ARG_UNUSED(id);
    ARG_UNUSED(data);

    k_sem_give(&ipm_sem);
}

static int mailbox_notify(void *priv, uint32_t id)
{
    ARG_UNUSED(priv);

    /* Mirror NXP's rpmsg_lite platform_notify(): always use MU channel 1,
     * payload = vring index << 16. */
    uint32_t msg = ((uint32_t)id) << 16;

    /* Result is ignored on purpose: a missing notification is not fatal,
     * the peer polls the vring anyway. */
    (void)IPM_SEND(ipm_handle, 0, 1, &msg, 4);

    return 0;
}

static int platform_init(void)
{
    struct metal_init_params metal_params = METAL_INIT_DEFAULTS;
    int status;

    status = metal_init(&metal_params);
    if (status) {
        return -1;
    }

    metal_io_init(&shm_io_data, (void *)SHM_START_ADDR, &shm_physmap,
                  SHM_SIZE, -1, 0, addr_translation_get_ops(shm_physmap));

    rsc_table_get(&rsc_table, &rsc_size);
    rsc_tab_physmap = (uintptr_t)rsc_table;
    metal_io_init(&rsc_io_data, rsc_table, &rsc_tab_physmap, rsc_size, -1, 0, NULL);

    if (!device_is_ready(ipm_handle)) {
        return -1;
    }

    ipm_register_callback(ipm_handle, platform_ipm_callback, NULL);

    status = ipm_set_enabled(ipm_handle, 1);
    if (status) {
        return -1;
    }

    return 0;
}

static struct rpmsg_device *create_rpmsg_vdev(void)
{
    struct fw_rsc_vdev_vring *vring_rsc;
    struct virtio_device *vdev;
    uint8_t st = 0;
    int ret, i;

    vdev = rproc_virtio_create_vdev(VIRTIO_DEV_DEVICE, VDEV_ID,
                                    rsc_table_to_vdev(rsc_table),
                                    &rsc_io_data, NULL, mailbox_notify, NULL);
    if (!vdev) {
        return NULL;
    }

    /* bounded wait for the host to set DRIVER_OK in the shared resource table */
    for (i = 0; i < 50; i++) {
        virtio_get_status(vdev, &st);
        if (st & VIRTIO_CONFIG_STATUS_DRIVER_OK) {
            break;
        }
        k_msleep(100);
    }

    if (!(st & VIRTIO_CONFIG_STATUS_DRIVER_OK)) {
        /* Do not touch the vrings with da == -1, that would fault. */
            rproc_virtio_remove_vdev(vdev);
        return NULL;
    }

    vring_rsc = rsc_table_get_vring0(rsc_table);
    ret = rproc_virtio_init_vring(vdev, 0, vring_rsc->notifyid,
                                  (void *)vring_rsc->da, &rsc_io_data,
                                  vring_rsc->num, vring_rsc->align);
    if (ret) {
        goto failed;
    }

    vring_rsc = rsc_table_get_vring1(rsc_table);
    ret = rproc_virtio_init_vring(vdev, 1, vring_rsc->notifyid,
                                  (void *)vring_rsc->da, &rsc_io_data,
                                  vring_rsc->num, vring_rsc->align);
    if (ret) {
        goto failed;
    }

    ret = rpmsg_init_vdev(&rvdev, vdev, NULL, &shm_io_data, NULL);
    if (ret) {
        goto failed;
    }

    return rpmsg_virtio_get_rpmsg_device(&rvdev);

failed:
    rproc_virtio_remove_vdev(vdev);
    return NULL;
}

/* The Linux imx_rproc DTB places the shared resource table at this address
 * (reserved-memory node "rsc-table@550ff000").  If the host has already
 * written a valid table there we must use that one, otherwise we end up
 * polling a private copy and never see DRIVER_OK / the vring addresses. */
#define HOST_RSC_ADDR 0x550ff000UL
#define HOST_RSC_SIZE 0x1000UL

static bool rsc_table_looks_valid(const void *p)
{
    const struct fw_resource_table *t = p;

    return (t->hdr.ver == 1) && (t->hdr.num >= 1) && (t->hdr.num <= 2);
}

static void rpmsg_thread(void *a, void *b, void *c)
{
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);

    int rc;

    rc = platform_init();
    if (rc != 0) {
        return;
    }

    if (rsc_table_looks_valid((void *)HOST_RSC_ADDR)) {
        rsc_table = (void *)HOST_RSC_ADDR;
        rsc_tab_physmap = HOST_RSC_ADDR;
        metal_io_init(&rsc_io_data, rsc_table, &rsc_tab_physmap,
                      HOST_RSC_SIZE, -1, 0, NULL);
    }

    rpdev = create_rpmsg_vdev();
    if (rpdev == NULL) {
        return;
    }

    /* Shared memory is not cleared by the host across a stop/start cycle, and
     * the host's avail/used indices may still hold values from the previous
     * session.  Drain whatever is pending *before* the endpoint exists: with
     * no endpoint bound, rpmsg drops these messages instead of replaying the
     * old script into the REPL. */
    rproc_virtio_notified(rvdev.vdev, RSC_NOTIFY_ID_ANY);

    rx_discard = true;

    rc = rpmsg_create_ept(&tty_ept, rpdev, RPMSG_TTY_NAME,
                          RPMSG_ADDR_ANY, RPMSG_ADDR_ANY,
                          rpmsg_tty_cb, NULL);
    if (rc != 0) {
        return;
    }

    /* Swallow anything the shared vring still holds from the previous
     * session (OpenAMP may deliver held buffers right after the endpoint is
     * created).  200 ms is enough for those to be drained. */
    k_msleep(200);
    rx_head = rx_tail = 0;
    rx_discard = false;

    tty_ready = true;
    /* dispatch incoming vring notifications in thread context */
    for (;;) {
        k_sem_take(&ipm_sem, K_FOREVER);
        /* The MU mailbox does not carry a usable per-vring id, and both RX
         * (host->remote) and TX-completion need servicing, so process all
         * vrings on every interrupt. */
        rproc_virtio_notified(rvdev.vdev, RSC_NOTIFY_ID_ANY);
    }
}

void mpy_rpmsg_start(void)
{
    k_thread_create(&rpmsg_thread_data, rpmsg_stack,
                    K_THREAD_STACK_SIZEOF(rpmsg_stack),
                    rpmsg_thread, NULL, NULL, NULL,
                    RPMSG_THREAD_PRIO, 0, K_NO_WAIT);
    k_thread_name_set(&rpmsg_thread_data, "rpmsg_tty");
}

bool mpy_rpmsg_ready(void)
{
    return tty_ready && (tty_ept.addr != RPMSG_ADDR_ANY);
}

bool mpy_rpmsg_available(void)
{
    return mpy_rpmsg_ready() && (rx_tail != rx_head);
}

int mpy_rpmsg_getchar(void)
{
    if (!mpy_rpmsg_ready() || rx_tail == rx_head) {
        return -1;
    }

    uint8_t c = rx_ring[rx_tail];
    rx_tail = (rx_tail + 1) % RX_RING_SIZE;

    return c;
}

void mpy_rpmsg_write(const char *buf, size_t len)
{
    if (!mpy_rpmsg_ready()) {
        return;
    }

    /* rpmsg default MTU is 512 bytes; keep some headroom */
    while (len > 0) {
        size_t chunk = MIN(len, 480);
        if (rpmsg_send(&tty_ept, buf, chunk) != RPMSG_SUCCESS) {
            /* no buffer available: drop, console must not block */
            return;
        }
        buf += chunk;
        len -= chunk;
    }
}

#endif /* CONFIG_OPENAMP */
