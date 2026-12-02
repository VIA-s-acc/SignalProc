# import: import matplotlib.pyplot as plt
# needs: region_spans, seconds_of
def plot_signal(x, fs, title, marks=(), regions=()):
    t = np.arange(x.shape[1]) / fs
    plt.figure(figsize=(9, 2.5))
    for ch, row in enumerate(x):
        plt.plot(t, row, linewidth=0.8, label=f"ch{ch}")
    top = plt.gca().get_xaxis_transform()
    for name, text in regions:
        for a, b in region_spans(text, fs, x.shape[1]):
            plt.axvspan(a / fs, b / fs, color="#E69F00", alpha=0.15)
            plt.text(a / fs, 0.98, " " + name, transform=top, va="top", fontsize=8, color="#E69F00")
    for at, label in marks:
        at = seconds_of(at)
        if 0 <= at <= x.shape[1] / fs:
            plt.axvline(at, color="#CC79A7", linestyle=":", linewidth=1)
            if label:
                plt.text(at, 0.86, " " + label, transform=top, va="top", fontsize=8, color="#CC79A7")
    plt.title(title)
    plt.xlabel("t, s")
    if x.shape[0] > 1:
        plt.legend(loc="upper right")
    plt.show()
