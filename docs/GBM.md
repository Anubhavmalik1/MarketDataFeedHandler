# Geometric Brownian Motion (GBM.md)

This document explains the mathematical model used for the Exchange Simulator.

## Mathematical Formulation
Geometric Brownian Motion (GBM) is a stochastic process used in quant finance (e.g. Black-Scholes) to model asset prices $S_t$.

The Stochastic Differential Equation (SDE) is:
$dS_t = \mu S_0 dt + \sigma S_t dW_t$

*   **Drift ($\mu$)**: The deterministic "trend".
*   **Volatility ($\sigma$)**: The amount of noise or "shock".
*   **Wiener Process ($dW_t$)**: Standard Brownian motion ($N(0, dt)$).

## Discrete Implementation
For simulation, we implement the Euler-Maruyama discretization:
$S_{t+\Delta t} = S_t (1 + \mu \Delta t + \sigma \sqrt{\Delta t} Z)$
where $Z \sim N(0, 1)$.

### Step Algorithm
1.  Generate two $U(0, 1)$ uniform random variables $u_1, u_2$.
2.  Use **Box-Muller transform** to get standard normal $Z$:
    $Z = \sqrt{-2 \ln u_1} \cos(2\pi u_2)$
3.  Calculate price increment $dS$.
4.  Apply to current price and update the `SymbolState`.

### Parameters used:
*   $\mu$: Set to `0.0` to simulate a mean-reverting or trendless high-frequency market.
*   $\sigma$: Randomized per symbol in $[0.01, 0.05]$ (1% to 5% daily volatility).
*   $\Delta t$: $0.001$ seconds (1ms per tick).
*   **Price floors**: A floor of $0.01$ is enforced to prevent symbols from reaching zero.
*   **Message Mixing**: 70% Quote messages (Bid/Ask) and 30% Trade messages (LTP) to simulate realistic liquidity depth.
