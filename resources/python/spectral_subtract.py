# needs: stft
def spectral_subtract(x, noise, lead, frame, alpha, beta):
    hop = max(1, frame // 4)
    out = np.empty_like(x)
    for ch, row in enumerate(x):
        segment = row[:lead] if noise is None else noise[min(ch, noise.shape[0] - 1)]
        level = np.zeros(frame // 2 + 1)
        spectra = stft(segment, frame, hop)
        for s in spectra:
            level += s.real * s.real + s.imag * s.imag
        level /= len(spectra)
        z = stft(row, frame, hop)
        power = np.maximum(z.real * z.real + z.imag * z.imag - alpha * level, beta * level)
        magnitude = np.hypot(z.real, z.imag)
        with np.errstate(all="ignore"):
            z = np.where(magnitude > 0, z * (np.sqrt(power) / magnitude), np.sqrt(power) + 0j)
        out[ch] = istft(z, frame, hop)[: row.size]
    return out
