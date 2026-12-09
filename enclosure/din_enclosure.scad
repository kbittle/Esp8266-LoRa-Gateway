// =============================================================================
// Esp8266-LoRa-Gateway: stand-alone DIN-rail enclosure (2 modules, 36 mm wide)
//
//   base        one piece: rail slots, fixed top hook, spring beam for the clip,
//               dovetail channel for the clip, 4 standoffs for the PCB's 3 mm holes
//   clip        sliding DIN-rail clip, one piece, like the DMB-4770 mounting
//               clip: slides into the base's channel from the bottom end and
//               snaps in; latch lip on the rail flange, pull tab below the box
//   cover       box with the front face: 2 x SMA, light pipe straight above
//               the LED, screwdriver access + wire entries for the 12 screw
//               terminals, USB-C opening in the side wall
//   cover_text  the front-face lettering, as a separate body for a second colour
//
// The base and cover are held together by 4 x M3 x 14 socket-head screws, put
// in from the back (the rail side; take the box off the rail first). Their heads
// sit in counterbores in the base's back face. They pass through the base
// standoffs and the PCB holes and go into M3 heat-set inserts in the cover pillars
// (or straight into the plastic with screw_mode = "tap"). The front face has no
// screw heads.
//
// Clip: the slider has a snap pin on a flexible arm. Pushed into the channel, the
// pin ducks under a spring beam in the base and pops up behind it. Pulling the tab
// (or pressing the box onto the rail) pushes the pin against the beam, which bends
// and pushes the clip back. To take the clip out, lever the arm out of the back face
// so the pin clears the beam, and pull.
//
// Coordinate frame (all mm). This is NOT the frame of front_panel.scad:
//   origin  = centre of the enclosure, on the back face (the face against the rail)
//   +z      = out of the wall, towards the front face
//   +x, +y  = as seen from the front: +x right, +y up. The board appears as in the
//             Gerber top view, so its coordinates map directly (LED end up).
//   The rail runs along x. Its centre line is at y = 0.
//
// Printing:
//   base:   back face down (as modelled). No supports. PETG/ASA: the spring beam flexes.
//   clip:   back face down (as modelled). No supports. PETG/ASA/nylon: the arm flexes.
//   cover:  front face down. The exported part is already flipped. No supports.
//   text:   same orientation as the cover, so the two STLs line up. Load both as
//           one multi-part object in the slicer and give the text a second colour.
//
// Sources: gerbers/Gerber_PCB1_2026-12-07.zip (positions from FlyingProbeTesting.json),
//          EN 60715 TS35 x 7.5 top-hat rail.
// =============================================================================

/* [Render] */
part = "assembly"; // [assembly, exploded, section, section_screw, section_clip, base, clip, cover, cover_text]
// Export base / clip / cover / cover_text in their print orientation
print_orient = true;

/* [Box] */
// Outside size (2 DIN modules ~ 36 mm wide)
box_w = 36.4;
box_l = 92.0;
// Wall thickness of the cover sides / ends
side_wall = 1.5;
end_wall = 2.25;
// Vertical edge radius
corner_r = 1.2;
// Front face thickness
front_t = 2.5;
// Clear height above the PCB, up to the inside of the front face
// (SMA bulkhead + u.FL pigtail need ~15 mm; screw terminals ~10 mm)
above_pcb = 20.0;

/* [Base and PCB] */
base_t = 5.0;
// PCB standoff height (clears the through-hole pins on the bottom)
standoff_h = 5.0;
standoff_d = 7.0;
pcb_w = 32.8;
pcb_l = 86.9;
pcb_t = 1.6;
// PCB mounting holes (Gerbers: 3.0 mm NPTH), offsets from the board centre
pcb_holes = [[-11.5, -28.45], [11.5, -28.45], [-11.5, 28.45], [11.5, 28.45]];
// Locating rim on the base, inside the cover walls
rim_h = 1.5;
rim_t = 1.2;

/* [Screws: M3 x 14 from the back] */
// insert = M3 heat-set insert in the cover pillars; tap = screw straight into the plastic
screw_mode = "insert"; // [insert, tap]
insert_d = 4.0;
insert_depth = 6.0;
tap_d = 2.6;
tap_depth = 10.0;
screw_clear_d = 3.4;
// Counterbore in the back face for the M3 socket heads (heads end up 0.2 mm below the face)
head_d = 6.2;
head_depth = 3.2;
// Cover pillar: narrow neck where it presses on the PCB (the LED is 3.6 mm from
// one hole), then wider round the insert
pillar_neck_d = 6.0;
pillar_neck_h = 2.0;
pillar_d = 7.6;

/* [DIN rail: slots and fixed hook in the base (TS35 x 7.5)] */
rail_w = 35.0;
// Flange thickness of the rail and clearance around it
flange_t = 1.0;
flange_gap = 0.3;
// How far the hook and the clip lip reach in over each flange
hook_overlap = 1.2;
// Depth of the flange slots in the back face
slot_d = 2.8;
// Width of the centre tongue that sits in the rail's channel
tongue_w = 25.0;

/* [Sliding clip (separate part) and its spring] */
// Slider cross-section: dovetail, width at the back face, thickness, flare per side
slider_w = 9.0;
slider_t = 2.6;
slider_flare = 1.8;
// Clearance per side between the slider and its channel
slider_fit = 0.25;
// Narrow nose at the top end of the slider, carrying the latch lip
slider_nose = 1.5;
// Pull tab: how far it sticks out below the box, and its width
tab_out = 5.5;
grip_w = 12.0;
// Spring beam in the base (fixed-fixed, across the box): length, thickness
spring_l = 28.0;
spring_t = 1.0;
// Travel the clip needs to release the rail
latch_travel = 2.2;
// Snap pin on the slider's flexible arm: -y face position, width, length, height
pin_y = -35.0;
pin_w = 4.0;
pin_l = 2.0;
pin_h = 1.2;
// Arm thickness (z) and the slots round it
arm_t = 2.0;
arm_slot = 0.5;
// Play between the pin and the spring beam
spring_play = 0.2;

/* [Front features] */
// SMA bulkhead holes
sma_hole_d = 6.6;
sma_pos = [[-8.5, -10.0], [8.5, -10.0]];
// Light pipe: SK9822 (U16) offset from the board centre (Gerbers)
led_pos = [5.444, 26.051];
pipe_face_d = 4.2;
pipe_bore_d = 4.5;
pipe_wall = 1.0;
// Tube stops this far above the PCB (clears the Ra-01H module next to the LED)
pipe_end_above_pcb = 3.4;

/* [Screw terminals: 2 x 6, 5.08 mm pitch] */
term_x = [-12.7, -7.62, -2.54, 2.54, 7.62, 12.7];
term_y = 37.8;
// Terminal block height above the PCB (GUESS: typical 5.08 mm block)
term_h = 10.0;
screwdriver_d = 3.8;
// Screwdriver guide block wall around the holes
guide_wall = 2.2;
// Wire entries in the end walls
wire_hole_d = 3.5;
wire_above_pcb = 4.0;

/* [USB-C (USB1) and buttons] */
usb_y = 4.969;
usb_above_pcb = 1.63;
usb_open_w = 13.0;
usb_open_h = 7.0;
usb_chamfer = 0.6;
// SW1/SW2 side buttons: holes for a pin (GUESS actuator height)
button_holes = false;
button_y = -20.558;
button_above_pcb = 1.5;
button_d = 2.5;

/* [Lettering] */
text_depth = 0.6;
font_main = "Liberation Sans:style=Bold";
font_narrow = "Liberation Sans Narrow:style=Bold";
title_1 = "WiFi - LoRa";
title_2 = "Gateway";
title_size = 4.2;
title_y = [13.0, 7.0];
status_text = "STATUS";
status_size = 2.6;
sma_labels = ["LoRa", "WiFi"];
sma_label_size = 3.0;
sma_label_dy = -8.5;
// Terminal labels, left to right, top row (y +, printed sideways) then bottom row (y -)
term_labels_top = ["5V", "GND", "3V3", "GND", "GND", "GND"];
term_labels_bot = ["2", "5", "13", "12", "14", "16"];
term_label_size = 2.4;
// Top-row labels are sideways and must fit between the holes and the top edge
term_label_top_size = 2.0;
term_label_dy = 4.6;
group_label_top = "POWER";
group_label_bot = "GPIO";
group_label_size = 2.4;
group_label_dy = 4.2;

/* [Quality] */
$fn = 48;

// -----------------------------------------------------------------------------
eps = 0.01;
hw = box_w / 2;
hl = box_l / 2;
iw = hw - side_wall;
il = hl - end_wall;
pcb_bot = base_t + standoff_h;
pcb_top = pcb_bot + pcb_t;
front_in = pcb_top + above_pcb;
front_z = front_in + front_t;
rail_edge = rail_w / 2;
// Clip geometry (lower flange, y < 0)
latch_face = -(rail_edge + 0.7);                 // slot outer wall = slider's top end
lip_z = slot_d - flange_t - flange_gap;          // top face of the hook lips
body_top_y = latch_face - slider_nose;           // dovetail ends here: the clip's stop
chan_top = slider_t + slider_fit;                // channel ceiling
pin_top = slider_t + pin_h;
spring_y1 = pin_y - spring_play;                 // spring beam, +y face
spring_y0 = spring_y1 - spring_t;
win_y0 = spring_y0 - latch_travel - 0.6;         // window round the beam and pin
win_y1 = pin_y + pin_l + 0.6;
arm_y0 = -hl - 1;                                // arm root (at the pull tab)
arm_y1 = pin_y + pin_l + 0.3;                    // arm tip

module box(x0, x1, y0, y1, z0, z1) { translate([x0, y0, z0]) cube([x1 - x0, y1 - y0, z1 - z0]); }
module rbox(w, l, z0, z1, r) {
    translate([0, 0, z0]) linear_extrude(z1 - z0)
        offset(r = r) square([w - 2 * r, l - 2 * r], center = true);
}
module stadium_x(w, h, len) {   // stadium in the y-z plane, extruded along +x
    rotate([90, 0, 90]) linear_extrude(len)
        hull() for (s = [-1, 1]) translate([s * (w - h) / 2, 0]) circle(d = h);
}

// ------------------------------- Base ----------------------------------------
// Slider cross-section in x-z (2D: x, z), grown by o
module slider_profile(o = 0) {
    a = slider_w / 2;
    f = slider_flare;
    offset(delta = o) polygon([[-a, 0], [a, 0], [a, slider_t - f], [a + f, slider_t],
                               [-a - f, slider_t], [-a, slider_t - f]]);
}
// Dovetail extruded along y, from y0 to y1
module dovetail(o, y0, y1) {
    translate([0, y1, 0]) rotate([90, 0, 0]) linear_extrude(y1 - y0) slider_profile(o);
}

module base() {
    a = slider_w / 2 + slider_fit;
    difference() {
        union() {
            rbox(box_w, box_l, 0, base_t, corner_r);
            // Locating rim inside the cover walls
            difference() {
                rbox(2 * (iw - 0.25), 2 * (il - 0.25), base_t - eps, base_t + rim_h, 0.5);
                rbox(2 * (iw - 0.25 - rim_t), 2 * (il - 0.25 - rim_t), base_t - 1, base_t + rim_h + 1, 0.1);
            }
            // Standoffs
            for (p = pcb_holes) translate([p[0], p[1], base_t - eps]) cylinder(d = standoff_d, h = standoff_h + eps);
            // Support bars under the board ends (behind the terminal pins)
            for (s = [-1, 1]) box(-14, 14, s > 0 ? 40.4 : -42.2, s > 0 ? 42.2 : -40.4, base_t - eps, pcb_bot);
        }
        // Screw clearance holes, with counterbores for the heads in the back face
        for (p = pcb_holes) {
            translate([p[0], p[1], -1]) cylinder(d = screw_clear_d, h = pcb_bot + 2);
            translate([p[0], p[1], -1]) cylinder(d = head_d, h = head_depth + 1);
        }
        // Flange slots in the back face, either side of the centre tongue
        box(-hw - 1, hw + 1, tongue_w / 2, rail_edge + 0.3, -1, slot_d);
        box(-hw - 1, hw + 1, latch_face, -tongue_w / 2, -1, slot_d);
        // Dovetail channel for the clip, open at the bottom end and the back face
        dovetail(slider_fit, -hl - 1, body_top_y);
        box(-a, a, -hl - 1, body_top_y, -1, eps);
        // Channel for the nose, into the flange slot
        box(-a, a, body_top_y - eps, latch_face + eps, -1, chan_top);
        // Groove for the snap pin, from the bottom end to the spring window
        box(-pin_w / 2 - 0.3, pin_w / 2 + 0.3, -hl - 1, win_y0 + eps, -1, pin_top + 0.3);
        // Window round the spring beam
        box(-spring_l / 2, spring_l / 2, win_y0, win_y1, -1, base_t + 1);
    }
    // Spring beam: full height outside the channel, above the channel in the middle
    xo = slider_w / 2 + slider_flare + slider_fit + 0.4;
    box(-spring_l / 2 - eps, spring_l / 2 + eps, spring_y0, spring_y1, chan_top, base_t);
    for (s = [-1, 1])
        box(s > 0 ? xo : -spring_l / 2 - eps, s > 0 ? spring_l / 2 + eps : -xo, spring_y0, spring_y1, 0, base_t);
    // Fixed top hook lip (y > 0)
    box(-hw + 1, hw - 1, rail_edge - hook_overlap, rail_edge + 0.3 + eps, 0, lip_z);
}

// ------------------------------- Clip ----------------------------------------
module clip() {
    a = slider_w / 2;
    hole_y = -hl - tab_out / 2 - 0.3;
    difference() {
        union() {
            dovetail(0, -hl - tab_out, body_top_y);
            // Nose and latch lip (chamfered lead-in, flat top that holds the flange)
            box(-a, a, body_top_y - eps, latch_face, 0, slider_t);
            translate([-a, 0, 0]) rotate([90, 0, 90]) linear_extrude(2 * a)
                polygon([[latch_face - eps, 0], [latch_face + hook_overlap + 0.7, lip_z], [latch_face - eps, lip_z]]);
            // Pull tab
            box(-grip_w / 2, grip_w / 2, -hl - tab_out, -hl - 0.8, 0, slider_t);
        }
        // Slots round the flexible arm, and the arm thinned from the top
        difference() {
            box(-pin_w / 2 - arm_slot, pin_w / 2 + arm_slot, arm_y0, arm_y1 + arm_slot, -1, slider_t + 1);
            box(-pin_w / 2, pin_w / 2, arm_y0 - 1, arm_y1, -2, slider_t + 2);
        }
        box(-pin_w / 2 - eps, pin_w / 2 + eps, arm_y0, arm_y1 + eps, arm_t, slider_t + 1);
        // Hole in the tab for a screwdriver tip
        translate([0, hole_y, -1]) cylinder(d = 2.4, h = slider_t + 2);
    }
    // Snap pin: vertical face towards the beam (-y), ramp on the leading side (+y)
    translate([-pin_w / 2, 0, 0]) rotate([90, 0, 90]) linear_extrude(pin_w)
        polygon([[pin_y, arm_t - eps], [pin_y + pin_l, arm_t - eps], [pin_y + pin_l, slider_t - 0.4],
                 [pin_y + 0.6, pin_top], [pin_y, pin_top]]);
}

// ------------------------------- Cover ---------------------------------------
module term_guides() {
    for (s = [-1, 1])
        box(term_x[0] - screwdriver_d / 2 - guide_wall, term_x[5] + screwdriver_d / 2 + guide_wall,
            s * term_y - screwdriver_d / 2 - guide_wall, s * term_y + screwdriver_d / 2 + guide_wall,
            pcb_top + term_h + 1.0, front_in + eps);
}

module cover_shell() {
    difference() {
        union() {
            difference() {
                rbox(box_w, box_l, base_t, front_z, corner_r);
                rbox(2 * iw, 2 * il, base_t - 1, front_in, 0.4);
            }
            // Screw pillars: press the PCB onto the standoffs and take the screws
            for (p = pcb_holes) translate([p[0], p[1], pcb_top]) {
                cylinder(d = pillar_neck_d, h = pillar_neck_h + eps);
                translate([0, 0, pillar_neck_h])
                    cylinder(d1 = pillar_neck_d, d2 = pillar_d, h = (pillar_d - pillar_neck_d) / 2 + eps);
                translate([0, 0, pillar_neck_h + (pillar_d - pillar_neck_d) / 2])
                    cylinder(d = pillar_d, h = front_in - pcb_top - pillar_neck_h - (pillar_d - pillar_neck_d) / 2 + eps);
            }
            // Light pipe tube
            translate([led_pos[0], led_pos[1], pcb_top + pipe_end_above_pcb])
                cylinder(d = pipe_bore_d + 2 * pipe_wall, h = front_in - pcb_top - pipe_end_above_pcb + eps);
            term_guides();
        }
        // Screws: insert pocket (or tapping hole) in the pillar end, blind
        for (p = pcb_holes) translate([p[0], p[1], pcb_top - 1])
            if (screw_mode == "insert") {
                cylinder(d = insert_d, h = insert_depth + 1);
                cylinder(d = tap_d, h = insert_depth + 1 + 3);   // room for the screw tip
            } else
                cylinder(d = tap_d, h = tap_depth + 1);
        // Light pipe: bore, snug hole in the face, lead-in at the bottom
        translate([led_pos[0], led_pos[1], pcb_top]) cylinder(d = pipe_bore_d, h = front_in - pcb_top);
        translate([led_pos[0], led_pos[1], front_in - 1]) cylinder(d = pipe_face_d, h = front_t + 2);
        translate([led_pos[0], led_pos[1], pcb_top + pipe_end_above_pcb - eps])
            cylinder(d1 = pipe_bore_d + 1.4, d2 = pipe_bore_d, h = 0.7);
        // SMA holes
        for (p = sma_pos) translate([p[0], p[1], front_in - 1]) cylinder(d = sma_hole_d, h = front_t + 2);
        // Terminal screwdriver holes, through the guides and the face
        for (s = [-1, 1], x = term_x)
            translate([x, s * term_y, pcb_top + term_h]) cylinder(d = screwdriver_d, h = front_z);
        // Wire entries in the end walls
        for (s = [-1, 1], x = term_x)
            translate([x, s * (il - 1), pcb_top + wire_above_pcb])
                rotate([s * -90, 0, 0]) cylinder(d = wire_hole_d, h = end_wall + 2);
        // USB-C opening in the -x wall (the board's left edge), with an outside chamfer
        translate([-hw - 1, usb_y, pcb_top + usb_above_pcb]) stadium_x(usb_open_w, usb_open_h, side_wall + 2);
        translate([-hw - eps, usb_y, pcb_top + usb_above_pcb])
            hull() {
                stadium_x(usb_open_w + 2 * usb_chamfer, usb_open_h + 2 * usb_chamfer, eps);
                translate([usb_chamfer, 0, 0]) stadium_x(usb_open_w, usb_open_h, eps);
            }
        // Optional reset/boot button holes
        if (button_holes)
            for (s = [-1, 1])
                translate([s > 0 ? iw - 1 : -hw - 1, button_y, pcb_top + button_above_pcb])
                    rotate([0, 90, 0]) cylinder(d = button_d, h = side_wall + 2);
        // Lettering recess
        translate([0, 0, front_z - text_depth]) linear_extrude(text_depth + 1) lettering();
    }
}

// All the front-face lettering, as 2D, in the cover frame (reads correctly from +z)
module label(t, pos, size, font = font_main) {
    translate(pos) text(t, size = size, font = font, halign = "center", valign = "center");
}
module lettering() {
    label(title_1, [0, title_y[0]], title_size);
    label(title_2, [0, title_y[1]], title_size);
    label(status_text, [led_pos[0], led_pos[1] - 5.4], status_size);
    for (i = [0 : len(sma_pos) - 1])
        label(sma_labels[i], [sma_pos[i][0], sma_pos[i][1] + sma_label_dy], sma_label_size);
    for (i = [0 : 5]) {
        // Top row turned 90 degrees: "GND" is wider than the 5.08 mm pitch
        translate([term_x[i], term_y + screwdriver_d / 2 + 0.5]) rotate(90)
            text(term_labels_top[i], size = term_label_top_size, font = font_narrow, halign = "left", valign = "center");
        label(term_labels_bot[i], [term_x[i], -term_y - term_label_dy], term_label_size, font_narrow);
    }
    label(group_label_top, [0, term_y - group_label_dy], group_label_size);
    label(group_label_bot, [0, -term_y + group_label_dy], group_label_size);
}

module cover_text() {
    translate([0, 0, front_z - text_depth]) linear_extrude(text_depth) lettering();
}

// Print orientation for the cover parts: front face down on z = 0
module cover_print(t = false) {
    translate([0, 0, front_z]) rotate([180, 0, 0])
        if (t) cover_text(); else cover_shell();
}

// ------------------------------ Context --------------------------------------
module pcb() {
    color("royalblue") difference() {
        translate([0, 0, pcb_bot + pcb_t / 2]) cube([pcb_w, pcb_l, pcb_t], center = true);
        for (p = pcb_holes) translate([p[0], p[1], pcb_bot - 1]) cylinder(d = 3.0, h = 4);
    }
    color("white") translate([led_pos[0], led_pos[1], pcb_top + 0.8]) cube([5, 5, 1.6], center = true);
    color("silver") translate([-pcb_w / 2 + 7.35 / 2, usb_y, pcb_top + 1.63]) cube([7.35, 8.94, 3.26], center = true);
    // Ra-01H (U2) and ESP module (U3)
    color("gray") translate([22.73 - 18.051, 59.07 - 44.815, pcb_top + 1.5]) cube([16, 17, 3], center = true);
    color("gray") translate([22.86 - 18.051, 40.77 - 44.815, pcb_top + 1.5]) cube([16, 24, 3], center = true);
    // Screw terminals
    color("seagreen") for (s = [-1, 1])
        translate([0, s * term_y, pcb_top + term_h / 2]) cube([6 * 5.08, 7.6, term_h], center = true);
}
module rail() {
    // TS35 x 7.5: flanges sit in the base's slots, the channel opens towards the box
    ft = slot_d;   // front face of the flanges
    color("silver", 0.8) translate([-40, 0, 0]) rotate([90, 0, 90]) linear_extrude(80)
        polygon([[-17.5, ft], [-12.5, ft], [-12.5, ft - 6.5], [12.5, ft - 6.5], [12.5, ft],
                 [17.5, ft], [17.5, ft - 1], [13.5, ft - 1], [13.5, ft - 7.5], [-13.5, ft - 7.5],
                 [-13.5, ft - 1], [-17.5, ft - 1]]);
}
module text_colored() { color("white") cover_text(); }
// M3 x 14 socket-head screws and heat-set inserts, for the views only
module screws() {
    for (p = pcb_holes) translate([p[0], p[1], 0]) {
        color("gold") translate([0, 0, 0.2]) cylinder(d = 5.5, h = 3.0);
        color("gold") translate([0, 0, 3.2]) cylinder(d = 3.0, h = 14);
        if (screw_mode == "insert")
            color("darkgoldenrod") translate([0, 0, pcb_top]) difference() {
                cylinder(d = 4.2, h = 5.7);
                translate([0, 0, -1]) cylinder(d = 3.0, h = 8);
            }
    }
}

clip_col = "slategray";
if (part == "clip") clip();
else if (part == "base") base();
else if (part == "cover") { if (print_orient) cover_print(false); else cover_shell(); }
else if (part == "cover_text") { if (print_orient) cover_print(true); else cover_text(); }
else if (part == "assembly") {
    color(clip_col) clip();
    color("dimgray") base();
    pcb();
    color("dimgray") cover_shell();
    text_colored();
    rail();
} else if (part == "exploded") {
    translate([0, -22, -6]) color(clip_col) clip();
    color("dimgray") base();
    translate([0, 0, 12]) pcb();
    translate([0, 0, 30]) { color("dimgray") cover_shell(); text_colored(); }
    rail();
} else if (part == "section") {
    // Cut along the box through the light pipe; view from -x
    intersection() {
        union() { color(clip_col) clip(); color("dimgray") base(); pcb(); color("dimgray") cover_shell(); text_colored(); rail(); }
        translate([led_pos[0], -100, -20]) cube([100, 200, 100]);
    }
} else if (part == "section_screw") {
    // Cut along the box through the right-hand screws; view from -x
    intersection() {
        union() { color(clip_col) clip(); color("dimgray") base(); pcb(); color("dimgray") cover_shell(); text_colored(); rail(); screws(); }
        translate([pcb_holes[1][0], -100, -20]) cube([100, 200, 100]);
    }
} else if (part == "section_clip") {
    // Cut through the middle of the DIN clip; view from +x
    intersection() {
        union() { color(clip_col) clip(); color("dimgray") base(); pcb(); color("dimgray") cover_shell(); rail(); }
        translate([-100, -100, -20]) cube([100, 200, 100]);
    }
}
