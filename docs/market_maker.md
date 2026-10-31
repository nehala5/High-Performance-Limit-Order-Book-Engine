# Adaptive Market Maker

`AdaptiveMarketMaker` is a simulated market-making agent for the in-tree order
book. It reads public book state, computes an Avellaneda-Stoikov style quote
pair, submits both sides through the engine's ordinary order-entry path, and
accounts for its own fills. It has no venue connectivity and makes no
profitability claim.

Files:

- `include/adaptive_market_maker.hpp`
- `src/adaptive_market_maker.cpp`
- `test/test_market_maker.cpp`
- `src/mm_demo.cpp`

## Design

The matching engine remains unaware of the agent. The agent owns:

- quote selection and requoting;
- inventory and PnL accounting;
- hard risk limits and the kill switch;
- spoof-response policy and decision logging.

The engine owns:

- price-time priority, matching, and order lifecycle;
- tick validation;
- the public book and execution reports.

The caller drives the agent:

1. Call `on_event()` for engine events.
2. Call `on_fill()` once for each execution against one of the agent's resting
   orders.
3. Call `on_timer()` on a clock tick. This is the only place that cancels or
   replaces quotes.
4. Optionally call `on_snapshot()` when the caller has an L2 snapshot. The timer
   also reads the book directly.

`on_event()` and `on_fill()` keep quote bookkeeping and accounting current.
`on_timer()` performs the risk check and the cancel/replace cycle.

## Quote model

The reservation price moves against inventory:

```text
r = mid - inventory * gamma * sigma^2 * horizon
```

The model spread is:

```text
spread = gamma * sigma^2 * horizon + (2 / gamma) * ln(1 + gamma / k)
```

The result is clamped to `min_spread_ticks` and `max_spread_ticks`. Volatility
is an EWMA of squared log mid returns. The bid is floored to the tick and the ask
is ceiled, so the pair never sits off the grid.

Quotes are widened when:

- order-book imbalance exceeds `imbalance_widen_threshold`;
- total depth is below `thin_depth_threshold`;
- the configured side has a detected void;
- a spoof score exceeds `spoof_threshold` under the `WIDEN` policy.

Quote size is reduced toward the position limit, under thin liquidity, and under
the `REDUCE_SIZE` spoof policy. Quotes never cross the external best bid or ask.
Self-crossing is prevented by forcing at least one tick between the bid and ask.

## Risk controls

Hard position and notional limits are enforced on both quote sides:

- `max_inventory`: absolute position limit. The bid stops at the long limit; the
  ask stops at the short limit.
- `max_notional`: additional positions cannot exceed this absolute notional.
- `max_quote_size`: cap per quote.
- `max_distance_from_mid_pct`: fat-finger guard on quote distance.

The kill switch trips when:

- equity is less than or equal to `-max_loss`; or
- peak-to-trough equity drawdown is at least `max_drawdown` when
  `max_drawdown > 0`.

On a kill, both quotes are cancelled. If `flatten_on_kill` is true and inventory
is non-zero, the agent sends a market order to flatten it. A killed agent does
not quote again.

## Signals

`ISignalSource` provides:

- `liquidity()`: depth, imbalance, walls, and void flags;
- `spoofing_score(side)`: a score in `[0, 100]`.

Tests can supply a mock. `EngineSignalSource` adapts the existing
`MicrostructureAnalyzer`, `SpoofDetector`, and `OrderBook`:

```cpp
EngineSignalSource signals(&book);
signals.set_microstructure(&micro);
signals.set_detector(&detector);
```

Spoof responses are configured with `spoof_response`:

- `WIDEN`: widen the affected side;
- `REDUCE_SIZE`: reduce the affected side's size;
- `PAUSE`: stop quoting the affected side for `spoof_cooldown_us`.

Every response, recovery, and kill is recorded in `decisions()`.

## Configuration

`MarketMakerConfig` can be loaded from JSON, key-value text, or a file:

```cpp
auto cfg = MarketMakerConfig::from_json(text, &err);
auto cfg = MarketMakerConfig::from_key_value(text, &err);
auto cfg = MarketMakerConfig::load("mm.cfg", &err);
```

Both text loaders reject unknown keys and invalid values. JSON values must be
scalars. `load()` treats a file as JSON when it starts with `{` or has a `.json`
extension; otherwise it uses key-value syntax.

### Parameters

| Key | Default | Meaning |
| --- | ---: | --- |
| `gamma` | `0.10` | Risk aversion; must be positive. |
| `k` | `50.0` | Order-arrival intensity; must be positive. |
| `horizon` | `1.0` | Rolling horizon in the volatility time unit. |
| `vol_decay` | `0.94` | EWMA lambda in `(0, 1)`. |
| `vol_window` | `512` | Retained squared-return history; `0` keeps all. |
| `tick_size` | `0.01` | Quote tick; `0` uses the book tick. |
| `base_size` | `10` | Base quote quantity. |
| `max_quote_size` | `20` | Maximum quote quantity. |
| `max_inventory` | `100` | Absolute position limit. |
| `max_notional` | `100000` | Absolute inventory notional limit. |
| `max_loss` | `1000` | Equity loss that trips the kill switch. |
| `max_drawdown` | `1000` | Drawdown that trips the kill switch; `0` disables. |
| `imbalance_widen_threshold` | `0.60` | Imbalance magnitude that starts widening. |
| `thin_depth_threshold` | `50.0` | Depth below which quotes widen and shrink. |
| `widening_factor` | `2.0` | Multiplier for adaptive widening. |
| `thin_liquidity_size_factor` | `0.5` | Size multiplier under thin liquidity. |
| `inventory_size_floor` | `0.10` | Minimum linear inventory size fraction. |
| `min_spread_ticks` | `1.0` | Minimum quoted spread. |
| `max_spread_ticks` | `100.0` | Maximum quoted spread. |
| `spoof_threshold` | `60.0` | Score at which a spoof response starts. |
| `spoof_response` | `pause` | `widen`, `reduce_size`, or `pause`. |
| `spoof_widen_factor` | `2.0` | Widening multiplier under `WIDEN`. |
| `spoof_size_factor` | `0.5` | Size multiplier under `REDUCE_SIZE`. |
| `spoof_cooldown_us` | `5000000` | Pause duration in microseconds. |
| `requote_threshold_ticks` | `1.0` | Mid move that triggers a requote. |
| `requote_interval_us` | `1000000` | Maximum quote age in microseconds. |
| `max_distance_from_mid_pct` | `0.05` | Maximum quote distance as a fraction of mid. |
| `participant_id` | `0` | Identity used in reports and decisions. |
| `flatten_on_kill` | `true` | Flatten inventory with a market order on kill. |

Validation requires positive `gamma`, `k`, `horizon`, `base_size`,
`max_quote_size`, `max_inventory`, `max_notional`, and `max_loss`.
`max_drawdown` must be non-negative.

## Accounting

The agent tracks signed inventory, cash, average entry price, realized and
unrealized PnL, equity, spread capture, fill count, fill rate, order-to-trade
ratio, quote uptime, peak equity, and maximum drawdown.

Cash moves opposite to signed position:

```text
cash -= signed_qty * fill_price
```

A passive buy fill attributes `mid - price` per unit to spread capture; a
passive sell fill attributes `price - mid`. The remaining equity component is
reported as inventory PnL.

`stats()` reflects the latest state. `inventory_history()` records bounded
inventory/equity samples.

## Build and run

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\mm_demo.exe
```

The demo runs a seeded synthetic mid walk with external anchor orders and
random market-order arrivals. It injects a temporary buy-side spoof signal,
prints the resulting pause/recovery decisions, the final report, and the book.
The seed makes the run deterministic.

## Limitations

- The simulation is not a venue model: there are no queue-position
  probabilities, latency, fees, adverse selection, or network effects.
- Volatility is per-update, not annualized or time-scaled. `horizon` is expressed
  in the same update units.
- PnL attribution is passive-fill spread capture plus a residual inventory
  component; it is not an execution-quality analysis.
- The agent uses only public book state and injected signals.
