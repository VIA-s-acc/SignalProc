# needs: samples_count
def region_spans(text, fs, n):
    spans = []
    for item in str(text).split(","):
        bounds = [b.strip() for b in item.split("..")]
        lo, hi = (samples_count(float(b[:-1]), fs) if b.endswith("s") else int(b) for b in bounds)
        lo, hi = min(lo, n), min(hi, n)
        if lo < hi:
            spans.append((lo, hi))
    return spans
