def take_region(x, spans):
    if not spans:
        return x[:, :0]
    return np.concatenate([x[:, a:b] for a, b in spans], axis=1)
