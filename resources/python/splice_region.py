def splice_region(base, part, spans, fade):
    w = np.zeros(base.shape[1])

    def ramp(k):
        if fade <= 0:
            return np.ones_like(k)
        return np.where(k < fade, 0.5 - 0.5 * np.cos(np.pi * k / fade), 1.0)

    for a, b in spans:
        i = np.arange(a, b, dtype=np.float64)
        w[a:b] = np.minimum(ramp(i - a), ramp(b - 1 - i))
    return base * (1 - w) + part * w
