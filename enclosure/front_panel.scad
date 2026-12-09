// =============================================================================
// Esp8266-LoRa-Gateway: replacement front panel for the Bud DMB-4770
// DIN-rail enclosure.
//
//   * 2 x SMA bulkhead holes (1/4"-36 thread)
//   * Shroud for a 4 mm flexible light pipe, run from the SK9822 LED (U16)
//     on the PCB to the front panel
//
// Print face-down (the front face on the bed) on an FDM printer. No supports
// are needed: the shroud leans at most ~28 degrees from vertical.
// Suggested settings: PETG or ABS/ASA, 0.4 mm nozzle, 0.2 mm layers, 4 walls,
// 30 % infill. Use a dark/opaque colour so the shroud does not glow.
//
// Coordinate frame (all mm):
//   origin  = centre of the panel's front face
//   +z      = into the enclosure, towards the PCB (the panel's front face is on z = 0)
//   +y      = enclosure long axis, towards the end of the board that has the LED
//   +x      = across the enclosure. Seen from the front, +x is on the LEFT
//             (you look along +z).
//
// Sources:
//   PCB:        gerbers/Gerber_PCB1_2026-12-07.zip (EasyEDA Pro)
//               board outline (1.651,1.365)-(34.451,88.265), 32.8 x 86.9
//               U16 SK9822 centre (23.495, 70.866) -> offset from board centre
//               dx = +5.444, dy = +26.051
//   Enclosure:  Bud drawing hb4770.pdf (DMB-4770, rev A)
//               body 36.3 x 90.2 x 57.5; board "A" (32.8 x 86.9) sits on the
//               base. The values marked (MEASURED-FROM-DRAWING) were scaled off
//               that drawing, not dimensioned on it: check them with calipers
//               against the stock cover before printing.
// =============================================================================

/* [Render] */
// What to render
part = "panel"; // [panel, context]

/* [Panel: fits the snap-in cover recess] */
// Panel size across the enclosure (stock cover ~32.3) (MEASURED-FROM-DRAWING)
panel_w = 32.0;
// Panel size along the enclosure (stock cover ~42.3) (MEASURED-FROM-DRAWING)
panel_l = 42.0;
// Panel thickness (stock cover ~2.0)
panel_t = 2.0;
// Corner radius of the panel outline
panel_r = 0.6;

/* [Snap hooks: on the long sides, centred; they latch into dmb4770_body.scad] */
snap_enable = true;
// Width of each hook along the long side
snap_w = 5.0;
// Leg thickness (flexes inwards)
snap_leg_t = 1.2;
// Leg length behind the panel, to the tip
snap_leg_len = 5.0;
// How far the catch sticks out past the leg's outer face
snap_catch = 0.8;
// Height of the catch; its flat face is at panel_t + snap_leg_len - snap_catch_h
// (z = 5.0 with the defaults: keep panel_catch_z in dmb4770_body.scad in step)
snap_catch_h = 2.0;
// Gap between the leg's outer face and the panel edge
snap_inset = 0.3;

/* [SMA bulkhead connectors] */
// Hole diameter for 1/4"-36 SMA (6.35 thread; FDM holes print small)
sma_hole_d = 6.6;
// Width across the D-flat if your SMA has one (0 = round hole)
sma_flat = 0;
// SMA centres, [x, y]. +x = viewer's LEFT
sma_pos = [[8.5, -6.0], [-8.5, -6.0]];
// Extra thickness around each SMA hole, behind the panel
sma_boss_h = 1.0;
sma_boss_d = 11.0;
// Labels debossed into the front face, same order as sma_pos ("" = none)
sma_labels = ["LoRa", "WiFi"];
label_size = 3.2;
label_depth = 0.4;
// Label offset from its hole centre, in y
label_dy = -7.0;

/* [Light pipe] */
// Light pipe diameter
pipe_d = 4.0;
// Hole in the front face: snug grip on the pipe
pipe_face_d = 4.2;
// Bore along the shroud: loose so the pipe slides through the bends
pipe_bore_d = 4.5;
// Shroud wall thickness
shroud_wall = 1.0;
// Where the pipe leaves the front face, y (x follows the LED)
pipe_exit_y = 13.0;

/* [PCB / LED position] */
// LED offset from the board centre (from the Gerbers, top view)
led_dx = 5.444;
led_dy = 26.051;
// Front face of the cover to the top of board "A" (MEASURED-FROM-DRAWING)
pcb_depth = 46.5;
// SK9822 5050 package height
led_h = 1.6;
// Gap left between the shroud end and the top of the LED
led_gap = 2.0;
// Straight (vertical) length at the LED end of the shroud
end_straight = 2.0;

/* [Quality] */
$fn = 48;
path_steps = 40;

// -----------------------------------------------------------------------------
// Derived values
// -----------------------------------------------------------------------------
// Seen from the front the board's +x is on the viewer's right, which is -x here.
led_x = -led_dx;
led_y = led_dy;
shroud_end_z = pcb_depth - led_h - led_gap;  // shroud's open end, above the LED
shroud_r = pipe_bore_d / 2 + shroud_wall;

// The pipe follows a cosine S-curve from (led_x, pipe_exit_y) at the back of the
// panel to (led_x, led_y) at shroud_end_z, so it starts and ends vertical.
// With the defaults: max lean 28 deg, min bend radius ~23 mm.
s_z0 = panel_t;
s_z1 = shroud_end_z - end_straight;

function pipe_y(z) =
    z <= s_z0 ? pipe_exit_y :
    z >= s_z1 ? led_y :
    pipe_exit_y + (led_y - pipe_exit_y) * (1 - cos(180 * (z - s_z0) / (s_z1 - s_z0))) / 2;

function pipe_pt(i) =
    let(z = s_z0 + (shroud_end_z - s_z0) * i / path_steps) [led_x, pipe_y(z), z];

// -----------------------------------------------------------------------------
// Geometry
// -----------------------------------------------------------------------------
module rounded_rect(w, l, r) {
    offset(r = r) square([w - 2 * r, l - 2 * r], center = true);
}

// A sphere-swept tube along the pipe path; extra extends both ends.
module swept(r, extra = 0) {
    for (i = [0 : path_steps - 1])
        hull() {
            translate(pipe_pt(i)) sphere(r = r);
            translate(pipe_pt(i + 1)) sphere(r = r);
        }
    if (extra > 0) {
        translate(pipe_pt(path_steps)) cylinder(r = r, h = extra);
        translate([led_x, pipe_exit_y, -extra]) cylinder(r = r, h = s_z0 + extra);
    }
}

module sma_hole() {
    if (sma_flat > 0)
        intersection() {
            circle(d = sma_hole_d);
            square([sma_flat, sma_hole_d + 1], center = true);
        }
    else
        circle(d = sma_hole_d);
}

module snap_hook(side) {   // side = +1 or -1 (x)
    xo = side * (panel_w / 2 - snap_inset);   // leg outer face
    // Leg
    translate([xo - side * snap_leg_t / 2, 0, panel_t + snap_leg_len / 2])
        cube([snap_leg_t, snap_w, snap_leg_len + 0.01], center = true);
    // Catch: flat face towards the panel, sloped lead-in towards the tip
    catch_h = snap_catch_h;
    translate([0, snap_w / 2, panel_t + snap_leg_len - catch_h])
        rotate([90, 0, 0])
            linear_extrude(snap_w)
                polygon([
                    [xo - side * snap_leg_t, 0],
                    [xo + side * snap_catch, 0],
                    [xo + side * snap_catch, 0.6],
                    [xo - side * snap_leg_t, catch_h],
                ]);
}

// Ribs on both sides of the shroud root so it does not snap off the panel.
module shroud_ribs() {
    rib_t = 1.6;
    translate([led_x - rib_t / 2, 0, 0])
        rotate([90, 0, 90])
            linear_extrude(rib_t)
                polygon([
                    [pipe_exit_y - shroud_r - 6, panel_t - 0.01],
                    [pipe_exit_y + 4.0,          panel_t - 0.01],
                    [pipe_pt(6)[1],              pipe_pt(6)[2]],
                    [pipe_exit_y,                panel_t + 10],
                ]);
}

module panel() {
    difference() {
        union() {
            // Plate
            linear_extrude(panel_t) rounded_rect(panel_w, panel_l, panel_r);
            // SMA bosses
            for (p = sma_pos)
                translate([p[0], p[1], panel_t - 0.01])
                    cylinder(d = sma_boss_d, h = sma_boss_h + 0.01);
            // Light-pipe shroud
            swept(shroud_r);
            translate([led_x, pipe_exit_y, 0]) cylinder(r = shroud_r, h = panel_t);
            shroud_ribs();
            // Snap hooks
            if (snap_enable) { snap_hook(1); snap_hook(-1); }
        }
        // SMA holes
        for (p = sma_pos)
            translate([p[0], p[1], -1])
                linear_extrude(panel_t + sma_boss_h + 2) sma_hole();
        // Pipe bore, plus the snug hole in the front face
        swept(pipe_bore_d / 2, extra = 5);
        translate([led_x, pipe_exit_y, -1]) cylinder(d = pipe_face_d, h = panel_t + 1);
        // Lead-in chamfer at the shroud's open end
        translate([led_x, led_y, shroud_end_z - 0.8])
            cylinder(d1 = pipe_bore_d, d2 = pipe_bore_d + 1.6, h = 0.81);
        // Trim the swept ends: flat at the LED end
        translate([0, 0, shroud_end_z + 50]) cube(100, center = true);
        translate([0, 0, -50]) cube(100, center = true);
        // Labels, mirrored so they read correctly from the front
        for (i = [0 : len(sma_pos) - 1])
            if (sma_labels[i] != "")
                translate([sma_pos[i][0], sma_pos[i][1] + label_dy, -0.01])
                    linear_extrude(label_depth + 0.01)
                        mirror([1, 0, 0])
                            text(sma_labels[i], size = label_size,
                                 halign = "center", valign = "center",
                                 font = "Liberation Sans:style=Bold");
    }
}

// Rough envelope of the enclosure interior and the PCB, for checking the fit.
// Not for printing.
module context() {
    panel();
    // PCB "A"
    color("royalblue", 0.5)
        translate([0, 0, pcb_depth + 0.8]) cube([32.8, 86.9, 1.6], center = true);
    // SK9822 LED
    color("white")
        translate([led_x, led_y, pcb_depth - led_h / 2]) cube([5, 5, led_h], center = true);
    // Ra-01H module next to the LED (U2: 16 x 17 x 3)
    color("silver", 0.6)
        translate([-(22.73 - 18.051), 59.07 - 44.815, pcb_depth - 1.5])
            cube([16, 17, 3], center = true);
    // Interior limits used to route the shroud (MEASURED-FROM-DRAWING)
    color("red", 0.15) {
        // Cover opening area
        translate([0, 0, 6]) cube([32.3, 43.0, 12], center = true);
        // Wall at the start of each terminal compartment
        for (s = [-1, 1])
            translate([0, s * (29.4 + 0.5), 25 + (pcb_depth - 25) / 2])
                cube([36, 1, pcb_depth - 25], center = true);
    }
}

if (part == "context") context();
else panel();
