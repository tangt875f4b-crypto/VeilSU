# VeilSU interaction and motion design

> Scope: shared design-system guidance for the Material 3 manager UI and future ColorOS-inspired presentation. Runtime adoption is incremental; this document does not claim every screen already follows it.

## Design principles

- Material 3 is the single UI foundation. Do not add Miuix or a second Compose UI toolkit.
- Keep screens quiet and readable: clear hierarchy, restrained color, useful whitespace, and few decorative surfaces.
- Use the active `MaterialTheme.colorScheme` so light, dark, AMOLED, Monet, and appearance overlays remain respected.
- Prefer solid surfaces and clear contrast. No liquid-glass styling, shine sweeps, or blur used only as decoration.
- ColorOS-inspired styling may be implemented as a theme/component layer on Material 3, not as a separate UI framework.

## Button hierarchy

- Primary action: filled capsule, 48 dp minimum touch height, horizontal padding around 18–22 dp.
- Secondary action: tonal capsule using `secondaryContainer` / `onSecondaryContainer`.
- Tertiary action: text-only; reserve for low-priority actions.
- Icon action: 44–48 dp touch target with a tooltip or content description.
- Destructive action: use `errorContainer` / `onErrorContainer`; never rely on color alone.
- Keep one visually dominant primary action per screen or dialog. Separate destructive actions from routine confirmation.

## Interaction states

| State | Treatment |
|---|---|
| Idle | Stable color; elevation only when it clarifies hierarchy |
| Pressed | Material ripple and restrained scale/tonal feedback |
| Focused | Visible focus indication with sufficient contrast |
| Disabled | Material disabled treatment; no misleading press feedback |
| Loading | Keep layout width stable, show a compact progress indicator, prevent duplicate submission |
| Selected | Clear selected treatment and readable icon/text contrast |
| Success/error | Concise status feedback; do not rely on color alone |

## Motion language

Motion should make state changes easier to understand, not make the interface busier.

| Interaction | Suggested duration |
|---|---:|
| Press feedback | 100–160 ms |
| Small state/color change | 160–220 ms |
| Card expand/collapse | 180–260 ms |
| Page/content transition | 220–300 ms |

- Prefer Compose animation primitives such as `animate*AsState`, `AnimatedVisibility`, `AnimatedContent`, and `updateTransition`.
- Use restrained fades and short translations; avoid exaggerated spring overshoot and perpetual decorative animation.
- Keep animation interruptible. It must never delay taps, scrolling, navigation, or accessibility actions.
- Respect system animator duration/accessibility preferences; provide a reduced-motion path for nonessential movement.
- Do not animate large areas when a small local state change communicates the same information.

## Performance guardrails

- Avoid large real-time blur regions, repeated expensive graphics-layer effects, and unnecessary per-frame recomposition.
- Do not run infinite animations for static decoration or off-screen content.
- Keep expensive work off the main thread; loading indicators must not mask a blocked UI.
- Prefer stable layouts during loading and state changes to prevent visible jumps.
- Validate on both high-end and modest devices: scrolling stays responsive, transitions remain smooth, and controls respond immediately.
- If an effect causes jank, simplify or remove it. A fast, clear interaction is more important than a decorative effect.

## Implementation and migration

- Material 3 is the only supported UI toolkit for manager screens. Miuix-specific screens/components should be migrated to Material 3 equivalents before their source and dependency are removed.
- Build shared components for repeated patterns instead of styling each screen independently.
- Preserve behavior, accessibility labels, navigation, loading/error handling, and settings compatibility during migration.
- Keep old backup fields readable where necessary, but do not expose or persist obsolete UI-framework selection settings.
- Roll out by shared shell and high-frequency flows first, then migrate feature screens and remove dead implementations after reference audits.
