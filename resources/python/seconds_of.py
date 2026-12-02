def seconds_of(value):
    value = str(value)
    return float(value[:-1]) if value.endswith("s") else float(value)
