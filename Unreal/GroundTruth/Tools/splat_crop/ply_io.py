"""Standard 3D Gaussian Splatting PLY (binary little endian, all float32) reader/writer. Offline, numpy only."""
import numpy as np


def read_ply(path):
    with open(path, "rb") as f:
        names, n, hdr_end = [], 0, 0
        while True:
            line = f.readline()
            t = line.decode("ascii", "replace").strip().split()
            if t[:1] == ["element"] and t[1] == "vertex":
                n = int(t[2])
            elif t[:1] == ["property"]:
                if t[1] != "float":
                    raise ValueError("only float32 properties supported: " + " ".join(t))
                names.append(t[2])
            elif t[:1] == ["end_header"]:
                hdr_end = f.tell()
                break
        data = np.fromfile(f, dtype="<f4", count=n * len(names)).reshape(n, len(names))
    return names, data


def write_ply(path, names, data):
    with open(path, "wb") as f:
        head = "ply\nformat binary_little_endian 1.0\nelement vertex %d\n" % len(data)
        head += "".join("property float %s\n" % k for k in names) + "end_header\n"
        f.write(head.encode("ascii"))
        np.ascontiguousarray(data, dtype="<f4").tofile(f)
