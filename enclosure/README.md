# Enclosure: 3D-printed parts for the DMB-4770

Parametric OpenSCAD models for the [Bud DMB-4770](https://www.budind.com/product/general-use-boxes/din-rail-mount-multi-board-box-series/dmb-4770/)
DIN-rail enclosure, for FDM printing. Each `.stl` is its `.scad` exported with the
default parameters.

| File | Part |
|------|------|
| `front_panel.scad` / `.stl` | Front panel. Replaces the snap-in cover: 2 × SMA holes and a shroud for a 4 mm light pipe from the LED |
| `dmb4770_body.scad` / `.stl` | Body. Replaces the stock body: USB-C opening, takes the front panel, fits the stock base and DIN clip |
| `din_enclosure.scad` → `din_base.stl`, `din_clip.stl`, `din_cover.stl`, `din_cover_text.stl` | Stand-alone DIN-rail enclosure, no Bud parts needed (see [below](#stand-alone-din-rail-enclosure)) |

<img src="images/assembly.png" width="400"> <img src="images/assembly_usb.png" width="400">

## Front panel

- 2 × SMA bulkhead holes (1/4"-36 thread), labelled **LoRa** and **WiFi**
- a curved shroud that guides a **4 mm flexible light pipe** from the SK9822 LED (U16) on
  the PCB to the front face
- 2 snap hooks that latch into the printed body

<img src="images/front_panel_preview.png" width="400"> <img src="images/front_panel_back.png" width="400">

<img src="images/front_panel_face.png" width="300"> <img src="images/front_panel_face_labels.png" width="300">

The front face, as seen from outside. In the second view the label recesses are filled in
white so they stand out.

The LED sits under the enclosure's shoulder, about 5 mm past the end of the panel. So the
pipe leaves the panel at y = 13 mm and follows an S-curve out to the LED. The maximum lean
is 28° and the minimum bend radius is about 23 mm. The shroud stops 2 mm above the LED.

<img src="images/front_panel_context.png" width="400"> <img src="images/front_panel_fit_check.png" width="400">

These two views show the panel with the PCB, the LED (white) and the Ra-01H module (grey).
The red areas are the interior limits used to route the shroud.

## Body

- Outside shape of the DMB-4770 body: raised centre, shoulders, terminal compartments
- **USB-C opening**, 13 × 7 mm with a chamfer, on the long wall at USB1. It is big enough for
  the plug's overmould to go in, so the plug seats fully.
- Recess, seat ledge and catches for the printed front panel
- Inner end walls that clamp the PCB onto the stock base
- Terminal compartments (`terminal_ends`): `holes` (default) has screw access holes on top
  and wire holes in the end, at the board's 5.08 mm terminal positions. `closed` has no
  holes. `open` leaves the top and end open for the stock terminal guards.
- Optional holes for the side-actuated reset/boot buttons SW1/SW2 (`button_holes = true`)
- 4 hooks that latch into the stock base

<img src="images/body_usb.png" width="400"> <img src="images/body_bottom.png" width="400">

<img src="images/section_usb.png" width="400"> <img src="images/section_long.png" width="400">

The cross-sections run through the USB-C opening (left) and along the light pipe (right).
They show the PCB and USB-C receptacle in place, the panel latched in, and the shroud
clearing the walls.

## Where the numbers come from

| Item | Value | Source |
|------|-------|--------|
| PCB outline | 32.8 × 86.9 mm | `gerbers/…GKO` |
| LED (U16) centre, from board centre | 5.44 mm across, +26.05 mm along | Gerber pick-and-place data (`FlyingProbeTesting.json`) |
| USB-C (USB1) centre, from board centre | on the board edge, +4.97 mm along | Gerber pick-and-place data |
| Body outside | 36.3 × 90.2 mm, 50.5 deep + base | Bud drawing `hb4770.pdf` |
| Cover recess | ~32.3 × 42.3 mm | scaled from the Bud drawing |
| Shoulder / terminal tops | ~9.75 / ~25.4 mm below the front | scaled from the Bud drawing |
| Front face to top of the PCB | ~46.5 mm | scaled from the Bud drawing |
| USB-C centre above the PCB | 1.63 mm | 16-pin top-mount USB-C shell (3.26 mm high) |

**Check before printing.** In the `.scad` files, values marked `MEASURED-FROM-DRAWING` were
scaled off Bud's drawing. Values marked `GUESS` are not on the drawing at all. Compare both
with your stock parts using calipers:

- **Base hooks (`base_hook_*`)**: the drawing doesn't show how the body latches onto the
  base. The defaults are 2 hooks on the inside of each end wall, 18 mm apart. Copy the
  real hooks from your stock body. If they don't match, set `base_hooks = false` and glue
  or tape the base on.
- **`body_h` and `pcb_depth`**: these set where the PCB sits. If the PCB is loose, reduce
  `clamp_gap` or increase `pcb_depth`.
- **USB-C height (`usb_above_pcb`)**: correct for a top-mount receptacle. If your
  connector is mid-mount, set it to about 0.

Print a quick fit test first. Cut the body at z ≈ 40 in the slicer and print only the
bottom part, which holds the USB-C opening and the base hooks. Check it against the base
and the PCB.

## Printing

| Part | Orientation | Supports |
|------|-------------|----------|
| Front panel | face down | none |
| Body | upside down: open bottom on the bed, cover recess up | on the build plate only, just under the 4 base hooks (none if `base_hooks = false`) |

- PETG or ASA, 0.2 mm layers, 3 to 4 walls, 20 to 30 % infill. Use a dark, opaque colour
  so the shroud and the body don't glow.
- Render times in OpenSCAD 2021.01: about 4 minutes for the panel (lower `path_steps` or
  `$fn` for faster previews), a few seconds for the body.

## Assembly

1. Fit the SMA bulkhead connectors to the panel with u.FL pigtails, and tighten the nuts
   on the front. The labels are set by `sma_labels` (set an entry to `""` for no label).
2. Put the PCB on the stock base and push the body down over it. The USB-C receptacle
   goes to the opening, and the hooks latch into the base.
3. Push the light pipe in from the front, through the shroud. Snap the panel into the
   body with the shroud at the LED end, then push the pipe in until it touches the LED.
4. Mark the pipe, take the panel off, and cut the pipe flush with the front face (or leave
   0.5 mm standing proud). Refit the panel.

## Parameters

Every dimension is a Customizer variable at the top of each `.scad`.

- `front_panel.scad`: `part = "context"` shows the panel with the PCB and the interior limits.
- `dmb4770_body.scad`: `part = "assembly"` shows the body, panel and PCB together.
  `section_usb` and `section_long` show the cross-sections above.
- The two files share the panel recess (`recess_*` = `panel_*` + clearance), the catch
  depth (`panel_catch_z`) and `pcb_depth`. Keep them in step.

## Stand-alone DIN-rail enclosure

`din_enclosure.scad` is a complete enclosure of its own, 2 DIN modules wide
(36.4 × 92 × 34 mm). It clips onto a TS35 × 7.5 rail and comes off again. The base and
cover are screwed together. Like the Bud DMB-4770, the rail clip is a separate slider that
fits into the base.

<img src="images/din_assembly.png" width="400"> <img src="images/din_front.png" width="220">

<img src="images/din_assembly_usb.png" width="400"> <img src="images/din_exploded.png" width="400">

| Part | STL | What it is |
|------|-----|------------|
| Base | `din_base.stl` | One piece: rail slots, fixed top hook, channel and spring beam for the clip, 4 standoffs for the PCB, counterbored screw holes in the back |
| Clip | `din_clip.stl` | Sliding rail clip: latch lip, snap pin on a flexible arm, pull tab |
| Cover | `din_cover.stl` | Box with the front face, the light pipe tube, the screwdriver guides, the USB-C opening and the 4 screw pillars |
| Lettering | `din_cover_text.stl` | Front-face text as a separate body, for a second colour |

**Front face**

The model's x and y match the Gerber top view, so the front face looks like the board seen
from above.

- 2 × SMA bulkhead holes (6.6 mm), labelled **LoRa** and **WiFi**
- A 4 mm light pipe hole straight above the SK9822 LED, labelled **STATUS**. A straight tube
  guides the pipe down to 1.8 mm above the LED. It stops above the Ra-01H module next to the
  LED, and the pipe carries on to the LED.
- The title **WiFi - LoRa / Gateway**
- 12 screwdriver holes (3.8 mm) over the screw terminals, with guide blocks down to the
  terminal tops. The labels come from the PCB: **5V GND 3V3 GND GND GND** (POWER) and
  GPIO **2 5 13 12 14 16**.
- No screw heads: the screws go in from the back

**Sides and ends**: there are 12 wire holes (3.5 mm) in the end walls, lined up with the
terminals. The USB-C opening (13 × 7 mm, chamfered) is in the left wall. Holes for the
SW1/SW2 buttons are optional (`button_holes`).

**Assembly with screws**: 4 × M3 × 14 socket-head screws go in from the back (the rail
side), so the box has to come off the rail to open it. Their heads sit in counterbores in
the base's back face, 0.2 mm below the surface, clear of the rail. They pass through the
base standoffs and the PCB's four 3 mm mounting holes, into M3 heat-set inserts (4.0 mm
hole, up to 6 mm long) in the ends of the cover pillars. The same screws clamp the PCB
between the standoffs and the pillars and close the box. To screw straight into the
plastic instead, set `screw_mode = "tap"`.

1. Press the inserts into the pillar ends with the cover lying face down.
2. Fit the SMA connectors and light pipe, put the PCB into the cover, and lay the base on.
3. Turn it over and drive the 4 screws in from the back.
4. Push the clip into its channel from the bottom (GPIO) end until it clicks.

The pillars are 6 mm wide for the first 2 mm above the PCB and 7.6 mm wide above that. The
narrow neck clears the LED, which is 3.6 mm from the top-right hole.

**DIN clip**: the base has slots for the rail flanges, a tongue that sits in the rail's
channel and a fixed hook over the top flange. The bottom flange is held by the clip, a
separate slider like Bud's mounting clip:

- The clip runs in a dovetail channel in the back of the base, from the bottom end up to
  the lower flange. Its top end has a lip with a sloped lead-in, so it snaps over the
  flange when you press the box on. The pull tab sticks out 5.5 mm below the box.
- **Spring**: a 28 mm beam across the base, just behind the channel. A pin on the clip sits
  against the beam. Pulling the clip down (or the rail pushing it) bends the beam, which
  pushes the clip back up. About 1.5 % strain at the 2.2 mm release travel.
- **Snap-in**: the pin is on a flexible arm cut into the clip. When you push the clip in,
  the pin's ramp ducks under the beam, and it pops up behind it with a click.
- To fit the box: hook the top over the rail, then press the bottom on.
- To remove the box: put a screwdriver in the hole in the tab, pull the tab down about 2 mm,
  and tilt the box off.
- To take the clip out of the base: with the box off the rail, lift the arm's free end out
  of the back face with a small screwdriver so the pin clears the beam, and pull the clip.

<img src="images/din_base_back.png" width="400"> <img src="images/din_assembly_back.png" width="400">

<img src="images/din_clip.png" width="400"> <img src="images/din_clip_back.png" width="400">

The back of the base with its clip channel and spring beam, the box from the back with the
clip in place, and the clip from the top (pin side) and the back.

<img src="images/din_section_screw.png" width="400"> <img src="images/din_section.png" width="400">

<img src="images/din_section_clip.png" width="400">

The cross-sections run through the right-hand screws (screws and inserts in gold), through
the light pipe and terminals, and through the clip on the rail (clip in blue-grey).

### Printing it

| Part | Orientation | Supports |
|------|-------------|----------|
| `din_base.stl` | back face down (as exported) | none |
| `din_clip.stl` | back face down (as exported) | none |
| `din_cover.stl` + `din_cover_text.stl` | front face down (as exported) | none |

- **Two colours, multi-material (AMS/MMU)**: load `din_cover.stl` and `din_cover_text.stl`
  together as one object with two parts (in Bambu/Orca/Prusa: add the text as a part), and
  give the text the second colour. The text is inlaid 0.6 mm into the front face. Turn on
  "detect thin walls": the small terminal labels have strokes of about 0.3 mm.
- **Two colours, single extruder**: print `din_cover.stl` alone. Change to the text colour
  at 0.6 mm and back to the body colour at 1.0 mm (pause or filament change at those
  heights). The bottoms of the letter recesses come out in the text colour.
- Use PETG or ASA rather than PLA for the base (its spring beam flexes) and PETG, ASA or
  nylon for the clip (its snap arm flexes). 0.2 mm layers.

### Parts list

| Qty | Part |
|-----|------|
| 4 | M3 × 14 socket-head screw (ISO 4762) |
| 4 | M3 heat-set insert, ≤ 6 mm long (or none, with `screw_mode = "tap"`) |
| 2 | SMA female bulkhead to u.FL pigtail |
| 1 | 4 mm flexible light pipe, about 25 mm |

### Check before printing

- **Terminal height (`term_h`)**: 10 mm is typical for 5.08 mm screw terminals. The guide
  blocks stop 1 mm above it. Measure yours.
- **Wire hole height (`wire_above_pcb`)**: 4 mm above the PCB. Match it to your terminal
  blocks' wire entry.
- **SMA depth behind the face (`above_pcb`)**: 20 mm of space above the PCB is enough for
  common SMA-to-u.FL pigtails.
- **Rail clip**: if it is too stiff or too weak, change `spring_t` (beam thickness). If the
  clip sticks or rattles in its channel, change `slider_fit`. If it is loose on the rail,
  change `flange_gap` or `hook_overlap`.
