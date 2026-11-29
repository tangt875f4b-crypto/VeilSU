# VeilSU interaction button direction

> Scope: visual/interaction specification only. This document does not change runtime behavior or replace existing Miuix/Material implementations.

## Visual language

- Material 3 Expressive foundation; use the app's active `MaterialTheme.colorScheme` so light, dark, AMOLED and Monet palettes remain respected.
- Primary action: filled capsule, 24–28 dp corner radius, 48 dp minimum height, horizontal padding 18–22 dp.
- Secondary action: tonal capsule using `secondaryContainer` / `onSecondaryContainer`.
- Tertiary action: text-only with no permanent container; reserve for low-priority actions.
- Icon action: 44–48 dp circular touch target; show a tooltip or content description.
- Destructive action: use `errorContainer` / `onErrorContainer`; never rely on red alone to communicate meaning.

## Interaction states

| State | Treatment |
|---|---|
| Idle | Stable color, subtle elevation only for primary floating actions |
| Pressed | Material ripple plus a restrained 0.98 scale response |
| Focused | Visible 2 dp outline using `outline` |
| Disabled | Material disabled content/container alpha; no press animation |
| Loading | Keep button width fixed, replace leading icon with a small progress indicator, prevent duplicate submission |
| Selected | Filled tonal capsule with clear icon/text contrast |

## Placement and hierarchy

1. One prominent primary action per screen or dialog.
2. Pair secondary actions beside/under the primary action; do not give both equal visual weight.
3. Keep destructive actions separated from routine confirmation actions.
4. Floating bottom actions use a single pill surface with grouped icon+label items; do not nest individual filled circles inside it.
5. Preserve 48 dp touch targets and readable labels; icon-only controls require accessibility descriptions.

## Motion

- Use the Material 3 motion scheme already configured by the app.
- Press feedback should be quick and subtle; no springy overshoot, glass blur, shine sweep, or liquid-glass layers.
- Respect system animation/transition settings.

## Implementation guardrails

- Build reusable wrappers around Material 3 components instead of styling each screen independently.
- Do not bypass the app's dynamic color, dark theme, AMOLED, or appearance overlays.
- Keep the Material and Miuix shells behaviorally consistent while allowing platform-native rendering.
- Roll out to high-frequency actions first (confirm/apply, install/flash, refresh, navigation), then audit secondary screens.
