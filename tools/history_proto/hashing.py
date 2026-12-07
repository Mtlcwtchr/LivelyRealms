"""splitmix64 и shash — те же, что в blueprints/proto/bpgen.py (BLUEPRINTS §8)."""
M64 = 0xFFFFFFFFFFFFFFFF


def splitmix64(x):
    x = (x + 0x9E3779B97F4A7C15) & M64
    z = x
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & M64
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & M64
    return z ^ (z >> 31)


def shash(*parts):
    h = 0
    for p in parts:
        for b in str(p).encode("utf-8"):
            h = splitmix64(h ^ b)
        h = splitmix64(h ^ 0xFF)
    return h


def unit(*parts):
    """Детерминированное число [0, 1) от набора меток."""
    return (shash(*parts) >> 11) / float(1 << 53)
