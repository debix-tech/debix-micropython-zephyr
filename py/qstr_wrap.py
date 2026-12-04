import sys

def wrap(files, out):
    with open(out, "w") as fo:
        for f in files:
            with open(f) as fi:
                for line in fi:
                    line = line.rstrip("\n")
                    fo.write('"%s"\n' % line if line.startswith("Q(") else line + "\n")

def unwrap(src, out):
    with open(out, "w") as fo, open(src) as fi:
        for line in fi:
            s = line.rstrip("\n")
            if len(s) >= 2 and s[0] == '"' and s[-1] == '"' and s[1:].startswith("Q("):
                s = s[1:-1]
            fo.write(s + "\n")

if sys.argv[1] == "wrap":
    wrap(sys.argv[2:-1], sys.argv[-1])
else:
    unwrap(sys.argv[2], sys.argv[3])
