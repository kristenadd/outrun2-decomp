// Draws the Arcade1Up Ridge Racer cabinet's button icons (START, VIEW, LIVE, the shifter's
// UP / DOWN, the gas and brake pedals, the wheel) as PNGs, in the look of the cabinet's own
// control-panel labels. Port-made art: no game data.
//   swift tools/button_prompts/cabinet_icons.swift icons <out dir> [size]     icons as PNGs (review)
//   swift tools/button_prompts/cabinet_icons.swift sheets <Xbox dir> <out dir> [scale]
// "sheets" takes the six Xbox prompt sheets (textures/load/Xbox, from fetch.sh) and writes a
// Cabinet set: each glyph the cabinet has a control for is replaced with its icon, and the
// title's "PRESS (A) BUTTON" becomes "PRESS START". [scale] (default 2) is the output's
// multiple of the game's sheet size. The output holds the downloaded art: keep it out of git.
import AppKit

let args = CommandLine.arguments
var outDir = "."
var S: CGFloat = 256   // icon cell, square

func rgb(_ r: Int, _ g: Int, _ b: Int, _ a: CGFloat = 1) -> NSColor {
    NSColor(srgbRed: CGFloat(r)/255, green: CGFloat(g)/255, blue: CGFloat(b)/255, alpha: a)
}

func render(_ w: CGFloat, _ h: CGFloat, _ draw: (CGContext) -> Void) -> NSBitmapImageRep {
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(w), pixelsHigh: Int(h),
        bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
        colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 32)!
    NSGraphicsContext.saveGraphicsState()
    let ctx = NSGraphicsContext(bitmapImageRep: rep)!
    NSGraphicsContext.current = ctx
    ctx.cgContext.setShouldAntialias(true)
    ctx.cgContext.interpolationQuality = .high
    draw(ctx.cgContext)
    NSGraphicsContext.restoreGraphicsState()
    return rep
}

func save(_ rep: NSBitmapImageRep, _ name: String) {
    let url = URL(fileURLWithPath: outDir).appendingPathComponent(name + ".png")
    try! rep.representation(using: .png, properties: [:])!.write(to: url)
}

func gradient(_ c: CGContext, _ path: CGPath, _ colors: [NSColor], from: CGPoint, to: CGPoint) {
    c.saveGState(); c.addPath(path); c.clip()
    let g = CGGradient(colorsSpace: CGColorSpace(name: CGColorSpace.sRGB),
                       colors: colors.map { $0.cgColor } as CFArray, locations: nil)!
    c.drawLinearGradient(g, start: from, end: to, options: [.drawsBeforeStartLocation, .drawsAfterEndLocation])
    c.restoreGState()
}

func font(_ name: String, _ size: CGFloat) -> NSFont { NSFont(name: name, size: size) ?? .boldSystemFont(ofSize: size) }

// Text as a path, centred on (cx, cy), scaled to fit maxW.
func textPath(_ s: String, _ f: NSFont, cx: CGFloat, cy: CGFloat, maxW: CGFloat, tracking: CGFloat = 0) -> CGPath {
    let attr = NSAttributedString(string: s, attributes: [.font: f, .kern: tracking])
    let line = CTLineCreateWithAttributedString(attr)
    let runs = CTLineGetGlyphRuns(line) as! [CTRun]
    let p = CGMutablePath()
    for run in runs {
        let rf = (CTRunGetAttributes(run) as NSDictionary)[kCTFontAttributeName] as! CTFont
        let n = CTRunGetGlyphCount(run)
        var glyphs = [CGGlyph](repeating: 0, count: n), pos = [CGPoint](repeating: .zero, count: n)
        CTRunGetGlyphs(run, CFRange(location: 0, length: n), &glyphs)
        CTRunGetPositions(run, CFRange(location: 0, length: n), &pos)
        for i in 0..<n {
            if let gp = CTFontCreatePathForGlyph(rf, glyphs[i], nil) {
                p.addPath(gp, transform: CGAffineTransform(translationX: pos[i].x, y: pos[i].y))
            }
        }
    }
    let b = p.boundingBoxOfPath
    let k = min(1, maxW / b.width)
    var t = CGAffineTransform(translationX: cx, y: cy).scaledBy(x: k, y: k)
        .translatedBy(x: -b.midX, y: -b.midY)
    return p.copy(using: &t)!
}

// Dark rim behind an icon so it reads on any background (as the game's own glyphs have).
func rim(_ c: CGContext, _ path: CGPath, _ width: CGFloat) {
    c.saveGState(); c.addPath(path); c.setLineWidth(width); c.setLineJoin(.round)
    c.setStrokeColor(rgb(18, 18, 18).cgColor); c.strokePath(); c.restoreGState()
}

// START / VIEW: white bold text on a black plate inside a bevelled silver frame.
func label(_ text: String, w: CGFloat, h: CGFloat) -> NSBitmapImageRep {
    render(w, h) { c in
        let m = h * 0.06
        let outer = CGRect(x: m, y: m, width: w - 2*m, height: h - 2*m)
        let r = outer.height * 0.26
        let outerP = CGPath(roundedRect: outer, cornerWidth: r, cornerHeight: r, transform: nil)
        rim(c, outerP, m * 1.6)
        gradient(c, outerP, [rgb(246, 246, 246), rgb(198, 198, 200), rgb(140, 140, 144), rgb(212, 212, 214)],
                 from: CGPoint(x: 0, y: outer.maxY), to: CGPoint(x: 0, y: outer.minY))
        // bevel: a thin inner groove
        let bevel = outer.insetBy(dx: h * 0.07, dy: h * 0.07)
        let bevelP = CGPath(roundedRect: bevel, cornerWidth: r * 0.75, cornerHeight: r * 0.75, transform: nil)
        gradient(c, bevelP, [rgb(120, 120, 124), rgb(236, 236, 238)],
                 from: CGPoint(x: 0, y: bevel.maxY), to: CGPoint(x: 0, y: bevel.minY))
        let plate = outer.insetBy(dx: h * 0.11, dy: h * 0.11)
        let plateP = CGPath(roundedRect: plate, cornerWidth: r * 0.6, cornerHeight: r * 0.6, transform: nil)
        gradient(c, plateP, [rgb(44, 44, 46), rgb(14, 14, 15), rgb(24, 24, 26)],
                 from: CGPoint(x: 0, y: plate.maxY), to: CGPoint(x: 0, y: plate.minY))
        let t = textPath(text, font("AvenirNext-Bold", plate.height * 0.78), cx: plate.midX, cy: plate.midY,
                         maxW: plate.width * 0.84, tracking: 1)
        c.addPath(t); c.setFillColor(rgb(250, 250, 250).cgColor); c.fillPath()
    }
}

// The shifter plate's arrows: pink triangle with orange lettering.
// DOWN sits on an up-pointing triangle, UP on a down-pointing one, as printed on the cabinet.
func shifter(_ text: String, pointsUp: Bool) -> NSBitmapImageRep {
    render(S, S) { c in
        let tw = S * 0.62, th = S * 0.50
        let cx = S / 2, cy = S * 0.5
        let tri = CGMutablePath()
        if pointsUp {
            tri.move(to: CGPoint(x: cx, y: cy + th/2 + S*0.05)); tri.addLine(to: CGPoint(x: cx + tw/2, y: cy - th/2 + S*0.05))
            tri.addLine(to: CGPoint(x: cx - tw/2, y: cy - th/2 + S*0.05))
        } else {
            tri.move(to: CGPoint(x: cx, y: cy - th/2 - S*0.05)); tri.addLine(to: CGPoint(x: cx + tw/2, y: cy + th/2 - S*0.05))
            tri.addLine(to: CGPoint(x: cx - tw/2, y: cy + th/2 - S*0.05))
        }
        tri.closeSubpath()
        let ty = pointsUp ? cy - th * 0.18 : cy + th * 0.12
        let f = font("DINAlternate-Bold", S * (pointsUp ? 0.25 : 0.33))
        let t = textPath(text, f, cx: cx, cy: ty, maxW: S * 0.86, tracking: S * 0.008)
        let both = CGMutablePath(); both.addPath(tri); both.addPath(t)
        rim(c, both, S * 0.045)
        if pointsUp {
            gradient(c, tri, [rgb(238, 70, 150), rgb(228, 56, 140)], from: CGPoint(x: cx, y: S), to: CGPoint(x: cx, y: 0))
        } else {   // the UP arrow fades to peach at its top left
            gradient(c, tri, [rgb(250, 200, 170), rgb(240, 110, 150), rgb(230, 58, 142)],
                     from: CGPoint(x: cx - tw/2, y: cy + th/2), to: CGPoint(x: cx + tw*0.15, y: cy - th*0.1))
        }
        c.saveGState(); c.addPath(t); c.setLineWidth(S * 0.012); c.setStrokeColor(rgb(160, 60, 20).cgColor)
        c.setLineJoin(.round); c.strokePath(); c.restoreGState()
        gradient(c, t, [rgb(255, 196, 30), rgb(248, 140, 30), rgb(240, 96, 30)],
                 from: CGPoint(x: cx - S*0.3, y: ty), to: CGPoint(x: cx + S*0.3, y: ty))
    }
}

// LIVE: yellow brush lettering, slanted, with the signal arcs above the I.
func live() -> NSBitmapImageRep {
    render(S, S) { c in
        let yellow = rgb(246, 226, 30)
        c.translateBy(x: S/2, y: S/2); c.rotate(by: 0.20); c.translateBy(x: -S/2, y: -S/2)
        let t = textPath("LIVE", font("Chalkduster", S * 0.44), cx: S * 0.54, cy: S * 0.38, maxW: S * 0.84)
        // signal: a dot and two outlined arcs, up and to the left of the lettering
        let o = CGPoint(x: S * 0.36, y: S * 0.64)
        let sig = CGMutablePath()
        sig.addEllipse(in: CGRect(x: o.x - S*0.035, y: o.y - S*0.035, width: S*0.07, height: S*0.07))
        let arcs = CGMutablePath()
        for (i, rad) in [S * 0.09, S * 0.155].enumerated() {
            arcs.addArc(center: o, radius: rad, startAngle: .pi * 0.28, endAngle: .pi * 0.92, clockwise: false)
            _ = i
        }
        let arcStroke = arcs.copy(strokingWithWidth: S * 0.040, lineCap: .round, lineJoin: .round, miterLimit: 4)
        let all = CGMutablePath(); all.addPath(t); all.addPath(sig); all.addPath(arcStroke)
        rim(c, all, S * 0.05)
        c.addPath(all); c.setFillColor(yellow.cgColor); c.fillPath()
        // the arcs are printed as outlines: dark centre line
        c.saveGState(); c.addPath(arcs); c.setLineWidth(S * 0.014); c.setLineCap(.round)
        c.setStrokeColor(rgb(40, 36, 10).cgColor); c.strokePath(); c.restoreGState()
    }
}

// Gas: the tall black pedal with its diamond-plate studs.
func gas() -> NSBitmapImageRep {
    render(S, S) { c in
        let body = CGRect(x: S * 0.33, y: S * 0.06, width: S * 0.34, height: S * 0.88)
        let bodyP = CGPath(roundedRect: body, cornerWidth: S * 0.05, cornerHeight: S * 0.05, transform: nil)
        rim(c, bodyP, S * 0.05)
        gradient(c, bodyP, [rgb(70, 72, 78), rgb(24, 24, 28), rgb(10, 10, 12)],
                 from: CGPoint(x: body.minX, y: body.maxY), to: CGPoint(x: body.maxX, y: body.minY))
        c.saveGState(); c.addPath(bodyP); c.clip()
        let cols = 3, rows = 9
        let dx = body.width / CGFloat(cols), dy = body.height / CGFloat(rows)
        for r in 0..<rows {
            for k in 0..<(cols + 1) {
                let x = body.minX + dx * (CGFloat(k) + (r % 2 == 0 ? 0.5 : 0.0))
                let y = body.minY + dy * (CGFloat(r) + 0.5)
                let ang: CGFloat = r % 2 == 0 ? 0.75 : -0.75
                let len = S * 0.065, wid = S * 0.018
                var tr = CGAffineTransform(translationX: x, y: y).rotated(by: ang)
                let stud = CGPath(roundedRect: CGRect(x: -len/2, y: -wid/2, width: len, height: wid),
                                  cornerWidth: wid/2, cornerHeight: wid/2, transform: &tr)
                c.addPath(stud); c.setFillColor(rgb(6, 6, 8).cgColor); c.fillPath()
                var tr2 = CGAffineTransform(translationX: x - S*0.004, y: y + S*0.005).rotated(by: ang)
                let hi = CGPath(roundedRect: CGRect(x: -len/2 + wid*0.4, y: -wid*0.15, width: len - wid*0.8, height: wid*0.35),
                                cornerWidth: wid*0.15, cornerHeight: wid*0.15, transform: &tr2)
                c.addPath(hi); c.setFillColor(rgb(120, 124, 134, 0.75).cgColor); c.fillPath()
            }
        }
        // gloss
        let gloss = CGRect(x: body.minX, y: body.midY, width: body.width * 0.55, height: body.height * 0.5)
        gradient(c, CGPath(rect: gloss, transform: nil), [rgb(255, 255, 255, 0.16), rgb(255, 255, 255, 0)],
                 from: CGPoint(x: gloss.minX, y: gloss.maxY), to: CGPoint(x: gloss.maxX, y: gloss.minY))
        c.restoreGState()
        c.addPath(bodyP); c.setLineWidth(S * 0.008); c.setStrokeColor(rgb(110, 112, 120).cgColor); c.strokePath()
    }
}

// Brake: the brushed-silver pad, wider at the top.
func brake() -> NSBitmapImageRep {
    render(S, S) { c in
        let top = S * 0.80, bot = S * 0.18, wt = S * 0.66, wb = S * 0.48, cx = S / 2
        let p = CGMutablePath()
        let rr = S * 0.05
        let pts = [CGPoint(x: cx - wt/2, y: top), CGPoint(x: cx + wt/2, y: top),
                   CGPoint(x: cx + wb/2, y: bot), CGPoint(x: cx - wb/2, y: bot)]
        p.move(to: CGPoint(x: (pts[0].x + pts[1].x)/2, y: top))
        for i in 1...4 { p.addArc(tangent1End: pts[i % 4], tangent2End: pts[(i + 1) % 4], radius: rr) }
        p.closeSubpath()
        rim(c, p, S * 0.05)
        gradient(c, p, [rgb(236, 236, 238), rgb(196, 198, 202), rgb(160, 162, 168), rgb(206, 208, 212)],
                 from: CGPoint(x: cx - wt/2, y: top), to: CGPoint(x: cx + wb/2, y: bot))
        // brushing: fine horizontal streaks
        c.saveGState(); c.addPath(p); c.clip()
        var seed: UInt32 = 12345
        func rnd() -> CGFloat { seed = seed &* 1664525 &+ 1013904223; return CGFloat(seed >> 8) / CGFloat(1 << 24) }
        var y = bot
        while y < top {
            let a = rnd() * 0.16
            c.setStrokeColor((rnd() < 0.5 ? rgb(255, 255, 255, a) : rgb(90, 90, 96, a)).cgColor)
            c.setLineWidth(S * 0.003 + rnd() * S * 0.004)
            c.move(to: CGPoint(x: cx - wt, y: y)); c.addLine(to: CGPoint(x: cx + wt, y: y)); c.strokePath()
            y += S * 0.006
        }
        c.restoreGState()
        c.addPath(p); c.setLineWidth(S * 0.010); c.setStrokeColor(rgb(120, 122, 128).cgColor); c.strokePath()
    }
}

// Wheel: the cabinet's black wheel (for steering prompts); turn -1 / 1 adds an arrow
// over its top for left / right.
func wheel(_ turn: Int = 0) -> NSBitmapImageRep {
    render(S, S) { c in
        let o = CGPoint(x: S/2, y: turn == 0 ? S/2 : S * 0.40), R = S * (turn == 0 ? 0.42 : 0.34), th = S * 0.085
        let ring = CGMutablePath()
        ring.addEllipse(in: CGRect(x: o.x - R, y: o.y - R, width: 2*R, height: 2*R))
        ring.addEllipse(in: CGRect(x: o.x - R + th, y: o.y - R + th, width: 2*(R - th), height: 2*(R - th)))
        let hub = CGPath(ellipseIn: CGRect(x: o.x - S*0.11, y: o.y - S*0.09, width: S*0.22, height: S*0.18), transform: nil)
        let spokes = CGMutablePath()
        spokes.addRect(CGRect(x: o.x - R + th*0.5, y: o.y - S*0.035, width: 2*R - th, height: S*0.07))
        spokes.addRect(CGRect(x: o.x - S*0.04, y: o.y - R + th*0.5, width: S*0.08, height: R - th*0.5))
        let all = CGMutablePath(); all.addPath(ring); all.addPath(hub); all.addPath(spokes)
        rim(c, all, S * 0.05)
        gradient(c, spokes, [rgb(210, 212, 216), rgb(130, 132, 138)], from: CGPoint(x: 0, y: o.y + R), to: CGPoint(x: 0, y: o.y - R))
        c.saveGState(); c.addPath(ring); c.clip(using: .evenOdd)
        let g = CGGradient(colorsSpace: CGColorSpace(name: CGColorSpace.sRGB),
                           colors: [rgb(84, 86, 92).cgColor, rgb(30, 30, 34).cgColor, rgb(14, 14, 16).cgColor] as CFArray, locations: nil)!
        c.drawLinearGradient(g, start: CGPoint(x: 0, y: o.y + R), end: CGPoint(x: 0, y: o.y - R), options: [])
        c.restoreGState()
        gradient(c, hub, [rgb(70, 72, 78), rgb(18, 18, 20)], from: CGPoint(x: 0, y: o.y + S*0.09), to: CGPoint(x: 0, y: o.y - S*0.09))
        if turn != 0 {
            // a bold curved arrow over the rim, pointing the way the wheel turns
            let ar = R + S * 0.10, a0: CGFloat = .pi * 0.80, a1: CGFloat = .pi * 0.20
            let arc = CGMutablePath()
            arc.addArc(center: o, radius: ar, startAngle: turn > 0 ? a0 : a1, endAngle: turn > 0 ? a1 + 0.22 : a0 - 0.22, clockwise: turn > 0)
            let body = arc.copy(strokingWithWidth: S * 0.075, lineCap: .butt, lineJoin: .round, miterLimit: 4)
            let tipA = turn > 0 ? a1 : a0
            let tip = CGPoint(x: o.x + cos(tipA) * ar, y: o.y + sin(tipA) * ar)
            // tangent pointing along the turn
            let tx = turn > 0 ? sin(tipA) : -sin(tipA), ty = turn > 0 ? -cos(tipA) : cos(tipA)
            let nx = -ty, ny = tx, hl = S * 0.13, hw = S * 0.10
            let head = CGMutablePath()
            head.move(to: CGPoint(x: tip.x + tx * hl * 0.6, y: tip.y + ty * hl * 0.6))
            head.addLine(to: CGPoint(x: tip.x - tx * hl * 0.4 + nx * hw, y: tip.y - ty * hl * 0.4 + ny * hw))
            head.addLine(to: CGPoint(x: tip.x - tx * hl * 0.4 - nx * hw, y: tip.y - ty * hl * 0.4 - ny * hw))
            head.closeSubpath()
            let arrow = CGMutablePath(); arrow.addPath(body); arrow.addPath(head)
            rim(c, arrow, S * 0.05)
            c.addPath(arrow); c.setFillColor(rgb(250, 202, 58).cgColor); c.fillPath()
        }
    }
}

// "PRESS START" in the title prompt's lettering: yellow, black outline, condensed bold.
func pressStart(w: CGFloat, h: CGFloat) -> NSBitmapImageRep {
    render(w, h) { c in
        let t = textPath("PRESS START", font("DINCondensed-Bold", h * 1.05), cx: w/2, cy: h/2,
                         maxW: w * 0.92, tracking: h * 0.04)
        rim(c, t, h * 0.13)
        c.addPath(t); c.setFillColor(rgb(250, 202, 58).cgColor); c.fillPath()
    }
}

// ---- sheets -------------------------------------------------------------------------------
enum Icon { case start, view, live, shiftDown, shiftUp, gas, brake, wheel, wheelLeft, wheelRight, pressStart }
func icon(_ i: Icon, _ w: CGFloat, _ h: CGFloat) -> NSBitmapImageRep {
    S = min(w, h)
    switch i {
    case .start: return label("START", w: w, h: min(h, w * 0.54))
    case .view: return label("VIEW", w: w, h: min(h, w * 0.54))
    case .live: return live()
    case .shiftDown: return shifter("DOWN", pointsUp: true)
    case .shiftUp: return shifter("UP", pointsUp: false)
    case .gas: return label("GAS", w: w, h: min(h, w * 0.54))
    case .brake: return label("BRAKE", w: w, h: min(h, w * 0.54))
    case .wheel: return wheel()
    case .wheelLeft: return wheel(-1)
    case .wheelRight: return wheel(1)
    case .pressStart: return pressStart(w: w, h: h)
    }
}
// Glyph boxes on the Xbox sheets, at their 4x size, top-down (measured from the art).
struct Edit { let x0: CGFloat, y0: CGFloat, x1: CGFloat, y1: CGFloat; let icon: Icon }
let sheets: [(String, [Edit])] = [
    ("spr_sprani_congrats_cvt_Exst/455717B2_512x512.dds", [Edit(x0: 1706, y0: 926, x1: 1806, y1: 1026, icon: .gas),
                                                          Edit(x0: 1818, y0: 926, x1: 1918, y1: 1026, icon: .gas)]),
    ("spr_sprani_etc_cvt_Exst/1F77CB88_128x128.dds", [
        Edit(x0: 120, y0: 24, x1: 216, y1: 88, icon: .shiftDown),     // LB: gear down
        Edit(x0: 232, y0: 24, x1: 328, y1: 88, icon: .shiftUp),       // RB: gear up
        Edit(x0: 372, y0: 24, x1: 468, y1: 88, icon: .brake),         // LT
        Edit(x0: 232, y0: 118, x1: 328, y1: 170, icon: .start),       // START
        Edit(x0: 118, y0: 182, x1: 218, y1: 282, icon: .wheel),       // left stick
        Edit(x0: 6, y0: 294, x1: 106, y1: 394, icon: .live),          // Y: LIVE
        Edit(x0: 118, y0: 294, x1: 218, y1: 394, icon: .view),        // X
        Edit(x0: 230, y0: 294, x1: 330, y1: 394, icon: .brake),       // B: back
        Edit(x0: 342, y0: 294, x1: 442, y1: 394, icon: .gas),         // A: select
        Edit(x0: 36, y0: 424, x1: 132, y1: 488, icon: .gas),          // RT
        Edit(x0: 289, y0: 409, x1: 383, y1: 504, icon: .wheelRight),  // d-pad right
        Edit(x0: 401, y0: 408, x1: 495, y1: 503, icon: .wheelLeft)]), // d-pad left
    ("spr_sprani_fruity_cvt_Exst/FA7BBB13_1024x512.dds", [Edit(x0: 2545, y0: 214, x1: 2645, y1: 314, icon: .brake),
                                                         Edit(x0: 2644, y0: 361, x1: 2744, y1: 461, icon: .view)]),
    ("spr_sprani_game_cvt_Exst/39229D64_1024x1024.dds", [Edit(x0: 3338, y0: 874, x1: 3438, y1: 974, icon: .brake),
                                                        Edit(x0: 3450, y0: 874, x1: 3550, y1: 974, icon: .gas),
                                                        Edit(x0: 3990, y0: 166, x1: 4090, y1: 266, icon: .view)]),
    ("spr_sprani_sumo_fe_cvt_Exst/616FC97B_512x128.dds", [Edit(x0: 1960, y0: 188, x1: 2036, y1: 264, icon: .gas)]),
    ("spr_sprani_sumo_fe_cvt_Exst/ACF61D7C_1024x512.dds", [Edit(x0: 2692, y0: 648, x1: 2788, y1: 712, icon: .gas)]),
    ("spr_sprani_sumo_fe_cvt_Exst/31C58963_512x256.dds", [Edit(x0: 100, y0: 317, x1: 646, y1: 383, icon: .pressStart)]),
]

func trimmed(_ rep: NSBitmapImageRep) -> CGImage {
    var x0 = rep.pixelsWide, y0 = rep.pixelsHigh, x1 = -1, y1 = -1
    for y in 0..<rep.pixelsHigh { for x in 0..<rep.pixelsWide where (rep.colorAt(x: x, y: y)?.alphaComponent ?? 0) > 0.03 {
        x0 = min(x0, x); y0 = min(y0, y); x1 = max(x1, x); y1 = max(y1, y) } }
    let img = rep.cgImage!
    return x1 < 0 ? img : img.cropping(to: CGRect(x: x0, y: y0, width: x1 - x0 + 1, height: y1 - y0 + 1))!
}
func rd32(_ d: [UInt8], _ o: Int) -> Int { Int(d[o]) | Int(d[o+1]) << 8 | Int(d[o+2]) << 16 | Int(d[o+3]) << 24 }
func wr32(_ d: inout [UInt8], _ o: Int, _ v: Int) { for i in 0..<4 { d[o+i] = UInt8((v >> (8*i)) & 0xff) } }

func buildSheets(_ inDir: String, _ outDir: String, _ scale: Int) {
    for (rel, edits) in sheets {
        let src = [UInt8](try! Data(contentsOf: URL(fileURLWithPath: inDir + "/" + rel)))
        let h = rd32(src, 12), w = rd32(src, 16)
        let masks = (0..<4).map { rd32(src, 92 + 4*$0) }
        let shift = masks.map { m -> Int in [0xff: 0, 0xff00: 8, 0xff0000: 16, 0xff000000: 24][m]! }
        // into an RGBA context, rows flipped: the sheets store the picture bottom row first
        let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w*4,
                            space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
        let buf = ctx.data!.assumingMemoryBound(to: UInt8.self)
        for y in 0..<h {
            let s = 128 + (h - 1 - y) * w * 4
            for x in 0..<w {
                let o = s + x*4
                let v = Int(src[o]) | Int(src[o+1]) << 8 | Int(src[o+2]) << 16 | Int(src[o+3]) << 24
                let a = (v >> shift[3]) & 0xff
                let d = (y * w + x) * 4
                for k in 0..<3 { buf[d+k] = UInt8(((v >> shift[k]) & 0xff) * a / 255) }
                buf[d+3] = UInt8(a)
            }
        }
        // CG's origin is bottom-left; the context's first memory row is its top
        for e in edits {
            let pad: CGFloat = 4
            let r = CGRect(x: e.x0 - pad, y: CGFloat(h) - e.y1 - pad, width: e.x1 - e.x0 + 2*pad, height: e.y1 - e.y0 + 2*pad)
            ctx.clear(r)
            let bw = e.x1 - e.x0, bh = e.y1 - e.y0
            // drawn larger, then trimmed to its painted edge so it fills the glyph's box
            let img = trimmed(icon(e.icon, bw * 2, bh * 2))
            let iw = CGFloat(img.width), ih = CGFloat(img.height)
            let k = min(bw / iw, bh / ih)
            ctx.interpolationQuality = .high
            ctx.draw(img, in: CGRect(x: e.x0 + (bw - iw*k)/2, y: CGFloat(h) - e.y1 + (bh - ih*k)/2, width: iw*k, height: ih*k))
        }
        // down to the output scale (the files are 4x)
        let name = (rel as NSString).lastPathComponent
        let base = name.split(separator: "_")[1].split(separator: ".")[0].split(separator: "x").map { Int($0)! }
        let ow = base[0] * scale, oh = base[1] * scale
        let out = CGContext(data: nil, width: ow, height: oh, bitsPerComponent: 8, bytesPerRow: ow*4,
                            space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
        out.interpolationQuality = .high
        out.draw(ctx.makeImage()!, in: CGRect(x: 0, y: 0, width: ow, height: oh))
        let ob = out.data!.assumingMemoryBound(to: UInt8.self)
        var dds = [UInt8](src[0..<128])
        wr32(&dds, 12, oh); wr32(&dds, 16, ow); wr32(&dds, 20, ow * 4); wr32(&dds, 28, 1)
        dds += [UInt8](repeating: 0, count: ow * oh * 4)
        for y in 0..<oh {
            let s = (oh - 1 - y) * ow * 4
            for x in 0..<ow {
                let p = (y * ow + x) * 4, a = Int(ob[p+3])
                var v = a << shift[3]
                for k in 0..<3 { v |= (a > 0 ? min(255, Int(ob[p+k]) * 255 / a) : 0) << shift[k] }
                let o = 128 + s + x*4
                for i in 0..<4 { dds[o+i] = UInt8((v >> (8*i)) & 0xff) }
            }
        }
        let dir = outDir + "/" + (rel as NSString).deletingLastPathComponent
        try! FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
        try! Data(dds).write(to: URL(fileURLWithPath: outDir + "/" + rel))
        print("\(rel): \(edits.count) glyphs, \(ow)x\(oh)")
    }
}

if args.count > 1 && args[1] == "sheets" {
    buildSheets(args[2], args[3], args.count > 4 ? Int(args[4])! : 2)
} else {
    outDir = args.count > 2 ? args[2] : "."
    S = CGFloat(args.count > 3 ? Double(args[3])! : 256)
    save(label("START", w: S, h: S * 0.46), "start")
    save(label("VIEW", w: S, h: S * 0.46), "view")
    save(shifter("DOWN", pointsUp: true), "shift_down")
    save(shifter("UP", pointsUp: false), "shift_up")
    save(live(), "live")
    save(gas(), "gas")
    save(brake(), "brake")
    save(wheel(), "wheel")
    save(wheel(-1), "wheel_left")
    save(wheel(1), "wheel_right")
    save(pressStart(w: S * 2, h: S * 0.25), "press_start")
    print("icons written to \(outDir)")
}
