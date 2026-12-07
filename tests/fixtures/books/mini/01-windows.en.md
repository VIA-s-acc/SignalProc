## Windows {#windows}

The Hann window of length $N$:

$$w[n] = \frac{1}{2}\left(1 - \cos\frac{2\pi n}{N-1}\right)$$

More on the window spectrum is in the [convolution section](#lti-convolution) and on the [FIR design](card:fir_design) card.

### Leakage {#leakage}

The wider the main lobe, the less leakage between neighbouring frequencies.
