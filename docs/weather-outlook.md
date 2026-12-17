# Home weather outlook

The watch face and Panel summarize cached daily forecast data rather than
fixed messages. The horizon is the current local calendar day and the next
two days; the existing four-day download is retained so the three-day window
still works after midnight without requesting more data. Stale or unavailable
forecasts continue to show their existing status instead of guessed weather.

Each day selects its strongest signal: thunderstorm, freezing rain, snow,
freezing minimum (0 °C or lower), strong gusts (60 km/h or higher), or rain
before ordinary temperatures. Rain probability and forecast weather codes
distinguish likely rain from a chance of rain. In the absence of these
conditions, highs of 30 °C or more indicate heat, lows below 5 °C indicate
cold nights, highs below 10 °C indicate cool weather, and highs of 10–25 °C
with lows of at least 5 °C indicate pleasant weather. Other mild days are warm.
Tomorrow and the following day compare highs and lows against the previous
day; changes of at least 5 °C are noteworthy, unless a stronger signal applies.

Examples: `Freeze today & tomorrow | Snow (+2)`, `Nice today | Rain next 2 days`,
`Cold tonight | Milder nights next 2 days`. Consecutive similar conditions
are combined. If space is insufficient the formatter abbreviates or omits the
least significant group, rather than clipping a day marker. The clock also
measures the text and can reduce its font from 16 to 14 pixels.

This is a compact forecast summary, not an official severe weather warning
or a guarantee of conditions at any particular hour.
