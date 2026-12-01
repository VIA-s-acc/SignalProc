+++
id = "region"
title = "Regions: take and splice"
theory = ["conv-signals", "cls-window-method"]
source = "src/pipeline/blocks_region.cpp"
function = "splice_region"
test = "tests/pipeline/test_regions.cpp"
views = ["signal"]
+++

## Purpose

A region is a named list of time intervals, the graph line `region speech = 0.42s..1.10s, 1.60s..2.35s`. The `take` block keeps only the region and joins its pieces in order: this way a spectrum or statistics cover the speech alone. The `splice` block takes the `base` input outside the region and the `part` input inside it: this way a processing step (denoising, a filter) acts on a part of the recording only.

## Formulas

An interval $[a_i, b_i)$ is written in seconds (`0.5s`) or in samples (`4000`). Seconds become samples by the input rate: $a_i = \operatorname{round}(t_i f_s)$. The intervals go in ascending order and do not overlap; the right bound is not included. The part of an interval past the end of a signal of length $N$ is dropped: $b_i \leftarrow \min(b_i, N)$.

`take` joins the pieces:

$$y = \bigl(x[a_1], \dots, x[b_1 - 1],\; x[a_2], \dots, x[b_2 - 1],\; \dots\bigr)$$

`splice` mixes the inputs with a weight $w[n]$:

$$y[n] = \bigl(1 - w[n]\bigr)\, \mathrm{base}[n] + w[n]\, \mathrm{part}[n]$$

Outside the region $w = 0$. Inside an interval $w$ rises as a raised cosine over $F$ samples from each edge:

$$g(k) = \begin{cases} \tfrac12 - \tfrac12 \cos(\pi k / F), & k < F, \\ 1, & k \ge F, \end{cases} \qquad w[n] = \min\bigl(g(n - a_i),\; g(b_i - 1 - n)\bigr).$$

The crossfade lies inside the region, so outside it the output equals `base` exactly. With $F = 0$ the switch is abrupt: a multiplication by a rectangular window with all its side lobes (§9.3) and, usually, an audible click. If an interval is shorter than $2F$, the rise and the fall meet and $w$ does not reach one.

## Algorithm and cost

1. The region text is parsed and checked: interval order, units, overlaps.
2. The bounds become samples and are clipped to the signal length. An interval that lies entirely past the end is skipped, and the block leaves a note about it.
3. `take` copies the pieces; `splice` copies `base` and recomputes the samples inside the intervals.

Time and memory $O(N)$.

## With this block's numbers

Region: {{block.region}}. The `splice` crossfade: {{block.fade}} at each edge, inside the region.

## Checks

These blocks have no numerical check in the interface: their correctness is pinned down by tests.

The tests compare `take` and `splice` with the same formulas written sample by sample in numpy, to $10^{-12}$; they cover an empty, a one-sample and a stereo input, a region past the end of the signal and parse errors.

## Links

- §9.3 — the window method: why an abrupt edge gives side lobes and a click.
- §0.1 — a signal of finite length $N$ and sample indices.
- The "Cut" block (`cut`) — one interval without joining.
- The "Fade in and out" block (`fade`) — the same raised cosine at the edges of the whole signal.

## Implementation

The crossfade weight at the edge of an interval; inside an interval the output is `x[i] * (1 - w) + z[i] * w`.

```cpp
double edge(std::size_t k, std::size_t fade) {
    if (fade == 0 || k >= fade) return 1.0;
    return 0.5 - 0.5 * std::cos(std::numbers::pi * static_cast<double>(k) / static_cast<double>(fade));
}
```
