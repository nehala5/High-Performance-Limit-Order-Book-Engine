# Natural Language (NL) Summarizer Module

The **NL Summarizer** module converts numeric engine state and structured outputs from the Limit Order Book (matching engine, liquidity analytics, spoofing detection, and adaptive market maker) into concise, auditable, human-readable market narratives and surveillance explanations.

---

## 1. Core Principles & Philosophy

1. **Zero Hallucination / Fact Attribution**: Every numeric claim, price, quantity, percentage, or assertion in the generated text originates directly from verified structured inputs. The summarizer never invents facts or external market events.
2. **Two-Layer Architecture**:
   - **Fact Extraction Layer**: A purely deterministic, $O(N)$ pass converting raw engine metrics into categorized, prioritized `Fact` objects with explicit severities (`Info`, `Notable`, `Critical`).
   - **Rendering Layer**: Translates structured facts into prose via `ITextRenderer`. By default, it uses `TemplateRenderer` (fully offline, deterministic, reproducible). An optional `LLMRenderer` supports model-assisted prose guarded by an automated number-fidelity validator that falls back to templates upon any hallucinated number.
3. **Surveillance Neutrality & Hedged Language**: Alert explanations explicitly employ hedged phrasing (e.g., *"pattern consistent with layering"*, *"statistical indicator"*). The module never asserts guilt, intent, or regulatory violations.
4. **Off-Hot-Path Execution**: Operates asynchronously on a consumer thread, periodic timer, or session boundary. Never blocks the order matching path.

---

## 2. Architecture

```
+-------------------------------------------------------------------------+
|                              SummaryInput                               |
| (Book State, Trade Stats, Liquidity Signals, Spoof Alerts, MM Metrics)  |
+-------------------------------------------------------------------------+
                                     |
                                     v
+-------------------------------------------------------------------------+
|                  Layer 1: Fact Extraction (Deterministic)               |
|                                                                         |
|  - Compares metrics against configured thresholds (ticks, mults, z-score)|
|  - Classifies severity: Info -> Notable -> Critical                     |
|  - Produces std::vector<Fact> sorted by priority                        |
+-------------------------------------------------------------------------+
                                     |
                                     v
+-------------------------------------------------------------------------+
|                     Layer 2: Rendering (ITextRenderer)                  |
|                                                                         |
|   +------------------------------------+                                |
|   |   TemplateRenderer (Default)       |                                |
|   |   - Deterministic, offline, fast   |                                |
|   |   - Fixed phrasing & formatting    |                                |
|   |   - Concise / Detailed / Technical |                                |
|   +------------------------------------+                                |
|                                                                         |
|   +------------------------------------+                                |
|   |   LLMRenderer (Guarded / Optional) |                                |
|   |   - Sends prompt with fact list    |                                |
|   |   - Runs NumberValidator           |                                |
|   |   - Rejection -> Fallback to Tmpl  |                                |
|   +------------------------------------+                                |
+-------------------------------------------------------------------------+
                                     |
                                     v
+-------------------------------------------------------------------------+
|                                Output                                   |
|   - Periodic Summary (3-6 sentences)                                    |
|   - Alert Explanation (Hedged surveillance description)                 |
|   - Session Report (Structured Markdown document)                       |
|   - JSON Audit Trail ({summary, facts[], generated_at, renderer})       |
+-------------------------------------------------------------------------+
```

---

## 3. Data Structures & Inputs

### `SummaryInput`
Represents the aggregated window $[t_0, t_1]$ across all engine subsystems:
- **`book` (`std::optional<BookStateInput>`)**: Best bid/ask, mid-price, spread, top-N bid/ask depth, and normalized order imbalance.
- **`trades` (`std::optional<TradeStatsInput>`)**: Execution volume, VWAP, high/low, trade count, signed price change, and buy/sell aggressor volume split.
- **`liquidity` (`std::optional<LiquiditySignalsInput>`)**: Depth near mid, bid/ask liquidity wall levels and sizes, liquidity voids, and imbalance trend.
- **`alerts` (`std::vector<SpoofAlert>`)**: Surveillance alerts, including participant ID, side, anomaly score, evidence orders, cancel latency, and pattern type.
- **`mm` (`std::optional<MarketMakerStatsInput>`)**: Optional automated market maker tracking: inventory, realized/unrealized/total PnL, quote uptime, fill rate, and triggered risk events.
- **Baselines**: `baseline_spread`, `baseline_volume_mean`, `baseline_volume_std`, `prev_book` for delta and standard deviation calculations.

Any missing optional field is gracefully omitted without affecting the integrity of other sections.

---

## 4. Fact Types and Thresholds

| Fact Type | Trigger Metric | Notable Threshold | Critical Threshold |
|---|---|---|---|
| **`PriceMove`** | Absolute price change in ticks | $\ge 4.0$ ticks | $\ge 10.0$ ticks |
| **`SpreadChange`** | Current spread vs baseline spread | $\ge 1.5\times$ (or $\le 0.67\times$) | $\ge 2.5\times$ |
| **`ImbalanceShift`** | Delta in depth imbalance or absolute level | $\Delta \ge 0.40$ or $|imb| \ge 0.70$ | $\Delta \ge 0.70$ |
| **`LiquidityWall`** | Single resting level size | $\ge 3.0\times$ average level depth | — |
| **`LiquidityVoid`** | Thin depth / gap in price ladder | Void detected | — |
| **`VolumeSpike`** | Trade volume z-score vs baseline | $z \ge 2.0$ | $z \ge 3.0$ |
| **`SpoofAlert`** | Automated spoofing anomaly score | Score $\ge 60.0$ | Score $\ge 80.0$ |
| **`MMRiskEvent`** | Risk limits or high inventory | $|inventory| \ge 50$ units | Limit breach / Kill switch |

### Quiet Market Handling
When all metrics remain below notable thresholds, the summarizer outputs a quiet market statement:
> *"Market conditions remained quiet with no notable price movement, spread deviations, or anomalous activity across the observation window."*
It never invents artificial market turbulence.

---

## 5. Style Presets

- **`Concise`**: 1–2 tight sentences focusing strictly on net price displacement, current mid, and any critical alert.
- **`Detailed`** *(Default)*: 3–5 balanced sentences covering price trajectory, high/low range, spread conditions, book depth, trading volume, and surveillance alerts.
- **`Technical`**: Exhaustive quantitative narrative including tick displacement, exact basis points, z-scores, trade aggression split, and level sizes.

---

## 6. Surveillance Language Rules

Surveillance alerts are sensitive. The NL Summarizer strictly enforces regulatory and factual neutrality:
- **Approved Hedged Phrasing**:
  - *"exhibited order submission patterns consistent with layering"*
  - *"automated statistical pattern indicator"*
  - *"does not constitute proof of intent or market manipulation"*
- **Prohibited Terminology**:
  - `fraud`, `illegal`, `criminal`, `cheating`, `manipulator`, `guilty`

---

## 7. Number Fidelity Validator & LLM Guardrails

When using `LLMRenderer`:
1. The fact list and constraints are sent to the LLM.
2. The response is intercepted by `NumberValidator::validate()`.
3. The validator extracts all numeric tokens via regex and checks that every number matches a number from `facts` or `SummaryInput` within a tolerance ($\pm 0.05$ absolute or $2\%$ relative).
4. If an unverified or hallucinated number is detected (or if the API times out / fails), the LLM response is rejected and the engine falls back to `TemplateRenderer`.

---

## 8. Limitations & Non-Goals

- **No Trading Recommendations**: Does not provide buy/sell signals, price forecasts, or trading advice.
- **No Legal Adjudication**: Alerts are statistical anomalies, not legal conclusions.
- **Latency Invariant**: Not intended for inner-loop execution inside matching cycles.
