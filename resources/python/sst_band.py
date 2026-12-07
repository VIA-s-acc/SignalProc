# needs: sst
def sst_band(x, fs, min_hz, max_hz, voices, mu):
    return np.stack([sst(row, fs, min_hz, max_hz, voices, mu, False) for row in x])
