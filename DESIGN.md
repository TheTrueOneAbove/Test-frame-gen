---
name: Frame Gen
description: An animator's light table for people who tune frame generation by hand
colors:
  table: "#0F0E0C"
  sheet: "#1C1B18"
  sheet-high: "#26241F"
  hairline: "#35322B"
  key-pencil: "#6CA8FF"
  tween-pencil: "#FF7A69"
  on-key: "#08162B"
  ink: "#F1EDE4"
  ink-2: "#B4AEA2"
  ink-3: "#948E82"
  lamp: "#FFE2B8"
  ok: "#6FD49A"
  warn: "#F2B950"
  bad: "#FF6A5E"
typography:
  display:
    fontFamily: "IBM Plex Sans"
    fontWeight: 600
  label:
    fontFamily: "IBM Plex Sans"
    fontSize: "14sp"
    fontWeight: 500
  body:
    fontFamily: "IBM Plex Sans"
    fontWeight: 400
rounded:
  control: "22dp"
  sheet: "26dp"
  dock: "34dp"
---

## Overview

Frame Gen's screen is a light table at night: a warm black desk, a lamp glowing from above,
and opaque drafting sheets laid on it. In-betweening is the product, so the visual language
borrows the animator's: blue pencil marks the key (real) frames, red pencil marks the
in-betweens (generated frames). The timing chart under the multiplier shows that cadence.

## Colors

- `table` is the page; `lamp` is a soft radial pool at the top 18% (custom lamp colours tint it).
- Sheets (`sheet`, `sheet-high`) are opaque, edged by a 1px `hairline`. No sheen, no gradient fills.
- `key-pencil` is the one action colour (primary buttons, selection, category labels).
- `tween-pencil` is used only for generated-frame marks. Never as a second accent.

## Typography

IBM Plex Sans throughout (OFL, bundled in `res/font`). Category labels are sentence case,
blue, weight 500, not small caps.

## Elevation & Depth

Floating chrome (dock, launch panel) lifts with a 6dp black shadow. With **Liquid glass** on,
the dock and orb buttons become real AGSL refracting lenses over the page and cast no shadow.
Liquid glass is off by default on phones, on for Quest, and unavailable in AMOLED.

## Components

- Segmented control: flat thumb, key-pencil at 20% fill and 40% edge.
- Timing chart: tall blue ticks for game frames, short red ticks for generated ones on a hairline.

## Do's and Don'ts

- Do keep sheets opaque unless the user turned liquid glass on.
- Don't use gradient text, glows, frosted decoration, or eyebrow labels.
- Don't use red for anything but generated frames and errors.
