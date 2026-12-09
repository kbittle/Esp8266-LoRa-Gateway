// =============================================================================
// Esp8266-LoRa-Gateway: 3D-printable body for the Bud DMB-4770 DIN-rail
// enclosure, with an opening for the PCB's USB-C connector (USB1).
//
// Use it with the stock DMB-4770 base and DIN clip, and with front_panel.scad
// in the cover recess.
//
// Coordinate frame (all mm), the same as front_panel.scad:
//   origin  = centre of the cover face (the front of the enclosure)
//   +z      = into the enclosure, towards the base and the DIN rail
//   +y      = long axis, towards the end of the board that has the LED
//   +x      = across. Seen from the front, +x is on the LEFT.
//
// Print it upside down: the open bottom (z = body_h) goes on the bed and the
// cover face points up. Enable supports on the build plate only. They are
// needed only under the base hooks, which hang below the bottom edge. Turn the
// hooks off (base_hooks = false) and nothing needs support.
//
// Sources:
//   Bud drawing hb4770.pdf (DMB-4770 rev A): 36.3 x 90.2 x 57.5 overall, PCB "A"
//   32.8 x 86.9 on the base. Values marked (MEASURED-FROM-DRAWING) were scaled
//   off the drawing; values marked (GUESS) are not shown on it at all. Check
//   both against your stock body before printing.
//   gerbers/Gerber_PCB1_2026-12-07.zip: USB1 at board (6.73, 49.78) mm,
//   rotation 270, mouth on the board edge at x = 1.651. Centre offset from the
//   board centre: dx = -16.4 (edge), dy = +4.969.
// =============================================================================

/* [Render] */
// body = printable part; assembly = body + front panel + PCB, for checking
part = "body"; // [body, assembly, section_usb, section_long]

/* [Outside shape] */
// Across (drawing: 36.30)
body_w = 36.3;
// Along (drawing: 90.20)
body_l = 90.2;
// Length of the raised centre section that holds the panel (MEASURED-FROM-DRAWING)
raised_l = 44.4;
// Length over the shoulders (MEASURED-FROM-DRAWING)
shoulder_l = 61.8;
// Depth of the shoulder top below the cover face (MEASURED-FROM-DRAWING)
shoulder_z = 9.75;
// Depth of the terminal-compartment tops below the cover face (MEASURED-FROM-DRAWING)
term_z = 25.4;
// Depth of the body's bottom edge, where the base starts (MEASURED-FROM-DRAWING)
body_h = 50.5;
// Wall and roof thickness
wall = 1.5;

/* [Front panel recess] */
// Recess for the panel (stock cover ~32.3 x 42.3)
recess_w = 32.3;
recess_l = 42.3;
// Recess depth = panel thickness (front_panel.scad panel_t)
recess_d = 2.0;
// Seat ledge under the panel: width and thickness
ledge_w = 1.0;
ledge_t = 1.5;
// Panel snap catches (front_panel.scad: flat face of the catch at this depth)
panel_catch_z = 5.0;
// Pocket the catches latch into: width along y, how deep it goes into the wall, height
catch_pocket_w = 6.0;
catch_pocket_depth = 0.75;
catch_pocket_h = 2.5;

/* [PCB] */
// Cover face to the top of the PCB (MEASURED-FROM-DRAWING; same as front_panel.scad)
pcb_depth = 46.5;
pcb_t = 1.6;
pcb_w = 32.8;
pcb_l = 86.9;
// Inner face of the walls that press the PCB onto the base, from the centre
clamp_y = 29.8;
// Gap between those walls and the PCB
clamp_gap = 0.1;

/* [USB-C opening] */
// USB1 offset along the board from its centre (Gerbers)
usb_y = 4.969;
// Which long wall: +1 = +x (the board's left edge, seen from the front)
usb_side = 1;
// Height of the receptacle's centre above the PCB (top-mount 16-pin USB-C: shell 3.26 high)
usb_above_pcb = 1.63;
// Opening size: big enough for the plug's overmould (USB-C spec max 12.35 x 6.5)
usb_open_w = 13.0;
usb_open_h = 7.0;
// Chamfer on the outside edge of the opening
usb_chamfer = 0.6;

/* [Reset / boot buttons (SW1, SW2), side-actuated, on the board edges] */
button_holes = false;
// SW1/SW2 offset along the board from its centre (Gerbers)
button_y = -20.558;
// Actuator height above the PCB (GUESS: check your switch)
button_above_pcb = 1.5;
button_d = 2.5;

/* [Terminal compartments] */
// holes = closed, with screw and wire holes for 5.08 mm terminal blocks;
// closed = no holes; open = top and end left open for the stock terminal guards
terminal_ends = "holes"; // [holes, closed, open]
// Terminal pin positions (Gerbers: 6 per end, 5.08 pitch, 37.8 from the centre)
term_x = [-12.7, -7.62, -2.54, 2.54, 7.62, 12.7];
term_y = 37.8;
// Screw access holes in the compartment top; offset of the screw from the pin row (towards the end)
screw_hole_d = 3.8;
screw_dy = 0.0;
// Wire entry holes in the end walls; height of the wire entry above the PCB (GUESS)
wire_hole_d = 3.5;
wire_above_pcb = 4.5;

/* [Base catches] */
// Hooks that latch into the stock base. Their positions and shape are not
// on the drawing (GUESS): copy them from your stock body.
base_hooks = true;
// [x, end] pairs: end = +1 / -1 for the +y / -y end wall
base_hook_pos = [[9, 1], [-9, 1], [9, -1], [-9, -1]];
base_hook_w = 5.0;
base_hook_t = 1.2;
// How far each hook hangs below the bottom edge
base_hook_len = 3.5;
// Catch size, and which way it points: +1 = outwards (towards the end), -1 = inwards
base_hook_catch = 0.6;
base_hook_catch_dir = 1;

/* [Quality] */
$fn = 48;

// -----------------------------------------------------------------------------
eps = 0.01;
hw = body_w / 2;                // outer half-width
iw = hw - wall;                 // inner half-width
in_end = body_l / 2 - wall;     // inner face of the end walls
raised_in = recess_l / 2;       // inner face of the raised section's end walls
pcb_top = pcb_depth;
pcb_bot = pcb_depth + pcb_t;

module box(x0, x1, y0, y1, z0, z1) {
    translate([x0, y0, z0]) cube([x1 - x0, y1 - y0, z1 - z0]);
}
// Box mirrored to both ends (y >= 0 given)
module box_ends(x0, x1, y0, y1, z0, z1) {
    for (s = [-1, 1]) mirror([0, s < 0 ? 1 : 0, 0]) box(x0, x1, y0, y1, z0, z1);
}
module stadium(w, h) {   // in the y-z plane, extruded along +x from x = 0
    rotate([0, 90, 0]) rotate([0, 0, 90])
        hull() for (s = [-1, 1]) translate([s * (w - h) / 2, 0, 0]) cylinder(d = h, h = 1, $fn = 48);
}

module outer() {
    box(-hw, hw, -raised_l / 2, raised_l / 2, 0, body_h);
    box(-hw, hw, -shoulder_l / 2, shoulder_l / 2, shoulder_z, body_h);
    box(-hw, hw, -body_l / 2, body_l / 2, term_z, body_h);
}

module cavity() {
    // Panel recess and the opening under the seat ledge
    box(-recess_w / 2, recess_w / 2, -recess_l / 2, recess_l / 2, -1, recess_d);
    box(-recess_w / 2 + ledge_w, recess_w / 2 - ledge_w,
        -recess_l / 2 + ledge_w, recess_l / 2 - ledge_w, 0, recess_d + ledge_t + eps);
    // Raised section, under the ledge
    box(-iw, iw, -raised_in, raised_in, recess_d + ledge_t, shoulder_z + wall + eps);
    // Main cavity, under the shoulders, between the clamp walls
    box(-iw, iw, -clamp_y, clamp_y, shoulder_z + wall, body_h + 1);
    // Terminal compartments
    box_ends(-iw, iw, clamp_y + wall, in_end, term_z + wall, body_h + 1);
    // PCB and base: runs under the clamp walls
    box(-iw, iw, -in_end, in_end, pcb_top - clamp_gap, body_h + 1);
}

// Pads that give the panel's snap catches something to latch under, plus the
// pocket behind them.
module catch_pads() {
    for (s = [-1, 1])
        mirror([s < 0 ? 1 : 0, 0, 0])
            box(recess_w / 2, iw + eps, -catch_pocket_w / 2, catch_pocket_w / 2,
                recess_d, panel_catch_z);
}
module catch_pockets() {
    for (s = [-1, 1])
        mirror([s < 0 ? 1 : 0, 0, 0]) {
            box(recess_w / 2 - eps, iw + catch_pocket_depth, -catch_pocket_w / 2, catch_pocket_w / 2,
                panel_catch_z, panel_catch_z + catch_pocket_h);
            // Clear the seat ledge where the hook legs pass
            box(recess_w / 2 - ledge_w - eps, recess_w / 2 + eps,
                -catch_pocket_w / 2, catch_pocket_w / 2, recess_d - eps, panel_catch_z + catch_pocket_h);
        }
}

module usb_cut() {
    z = pcb_top - usb_above_pcb;
    mirror([usb_side < 0 ? 1 : 0, 0, 0]) {
        translate([iw - 1, usb_y, z]) scale([wall + 2, 1, 1]) stadium(usb_open_w, usb_open_h);
        // Outside chamfer
        translate([hw - usb_chamfer, usb_y, z])
            hull() {
                scale([eps, 1, 1]) stadium(usb_open_w, usb_open_h);
                translate([usb_chamfer + eps, 0, 0])
                    scale([eps, 1, 1]) stadium(usb_open_w + 2 * usb_chamfer, usb_open_h + 2 * usb_chamfer);
            }
    }
}

module button_cuts() {
    // One button on each long wall
    for (s = [-1, 1])
        translate([s > 0 ? iw - 1 : -hw - 1, button_y, pcb_top - button_above_pcb])
            rotate([0, 90, 0]) cylinder(d = button_d, h = wall + 2, $fn = 32);
}

module terminal_cuts() {
    if (terminal_ends == "holes") {
        for (s = [-1, 1], x = term_x) {
            // Screw access, through the compartment top
            translate([x, s * (term_y + screw_dy), term_z - 1])
                cylinder(d = screw_hole_d, h = wall + 2);
            // Wire entry, through the end wall
            translate([x, s * (body_l / 2 + 1), pcb_top - wire_above_pcb])
                rotate([90, 0, 0])
                    translate([0, 0, s > 0 ? 0 : -(wall + 2)])
                        cylinder(d = wire_hole_d, h = wall + 2);
        }
    } else if (terminal_ends == "open") {
        // Leave a frame: open top and open end, for the stock guards
        box_ends(-iw, iw, clamp_y + wall, body_l / 2 + 1, term_z - 1, pcb_top - 1.0);
    }
}

module base_hook(x, end) {
    y_in = end * in_end;                       // inner face of the end wall
    yc = y_in - end * base_hook_t / 2;         // hook sits against the inside of the end wall
    translate([x, yc, body_h + base_hook_len / 2 - eps])
        cube([base_hook_w, base_hook_t, base_hook_len + 2 * eps], center = true);
    // Catch at the tip
    dir = end * base_hook_catch_dir;
    face = dir > 0 ? y_in : y_in - end * base_hook_t;
    translate([x - base_hook_w / 2, 0, 0])
        rotate([90, 0, 90]) linear_extrude(base_hook_w)
            polygon([
                [face, body_h + base_hook_len],
                [face + dir * base_hook_catch, body_h + base_hook_len - 0.6],
                [face + dir * base_hook_catch, body_h + base_hook_len - 1.2],
                [face, body_h + base_hook_len - 1.2 - base_hook_catch],
            ]);
}

module body() {
    difference() {
        union() {
            difference() {
                outer();
                cavity();
            }
            catch_pads();
        }
        catch_pockets();
        usb_cut();
        if (button_holes) button_cuts();
        terminal_cuts();
    }
    if (base_hooks)
        for (h = base_hook_pos) base_hook(h[0], h[1]);
}

// -----------------------------------------------------------------------------
// Assembly view, for checking the fit (not for printing)
// -----------------------------------------------------------------------------
use <front_panel.scad>

module pcb() {
    color("royalblue") translate([0, 0, pcb_top + pcb_t / 2]) cube([pcb_w, pcb_l, pcb_t], center = true);
    // USB-C receptacle: 8.94 x 7.35 x 3.26, mouth on the board edge
    color("silver")
        translate([usb_side * (pcb_w / 2 - 7.35 / 2), usb_y, pcb_top - 3.26 / 2])
            cube([7.35, 8.94, 3.26], center = true);
    // SK9822 LED
    color("white") translate([-5.444, 26.051, pcb_top - 0.8]) cube([5, 5, 1.6], center = true);
}

if (part == "body") body();
else if (part == "assembly") {
    color("lightgray", 0.45) body();
    color("steelblue") panel();
    pcb();
} else if (part == "section_usb") {
    // Cut across the enclosure through the USB-C opening; view from +y
    intersection() {
        union() { color("lightgray") body(); color("steelblue") panel(); pcb(); }
        translate([-50, -100, -10]) cube([100, 100 + usb_y, 80]);
    }
} else if (part == "section_long") {
    // Cut along the enclosure through the light pipe; view from +x
    intersection() {
        union() { color("lightgray") body(); color("steelblue") panel(); pcb(); }
        translate([-100 - 5.444, -60, -10]) cube([100, 120, 80]);
    }
}
