import AppKit

func paint(_ size: Int) throws {
    let tile = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: size, pixelsHigh: size,
        bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
        colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: tile)
    defer { NSGraphicsContext.restoreGraphicsState() }
    let ctx = NSGraphicsContext.current!.cgContext
    ctx.scaleBy(x: CGFloat(size) / 1024, y: CGFloat(size) / 1024)
    let square = NSBezierPath(roundedRect: NSRect(x: 82, y: 82, width: 860, height: 860),
                              xRadius: 196, yRadius: 196)
    NSGradient(starting: NSColor(srgbRed: 0.13, green: 0.5, blue: 1, alpha: 1),
               ending: NSColor(srgbRed: 0.10, green: 0.20, blue: 0.70, alpha: 1))!.draw(in: square, angle: -72)
    func pill(_ x: Int, _ y: Int, _ w: Int, _ h: Int, _ color: NSColor) {
        color.setFill()
        let r = CGFloat(min(w, h)) / 2
        NSBezierPath(roundedRect: NSRect(x: x, y: y, width: w, height: h), xRadius: r, yRadius: r).fill()
    }
    pill(432, 766, 160, 84, .white)
    pill(243, 650, 126, 96, NSColor(srgbRed: 1, green: 0.78, blue: 0.16, alpha: 1))
    pill(655, 650, 126, 96, NSColor(srgbRed: 0.25, green: 0.84, blue: 1, alpha: 1))
    pill(212, 176, 600, 600, .white)
    pill(252, 216, 520, 520, NSColor(srgbRed: 0.04, green: 0.07, blue: 0.16, alpha: 1))
    pill(382, 430, 72, 125, .white)
    pill(570, 430, 72, 125, .white)
    let name = size == 1024 || size == 64 ? "icon_\(size/2)x\(size/2)@2x" : "icon_\(size)x\(size)"
    let folder = URL(fileURLWithPath: CommandLine.arguments[1])
    let data = tile.representation(using: .png, properties: [:])!
    try data.write(to: folder.appendingPathComponent(name + ".png"))
    if [32,256,512].contains(size) {
        try data.write(to: folder.appendingPathComponent("icon_\(size/2)x\(size/2)@2x.png"))
    }
}
for size in [16,32,64,128,256,512,1024] { try paint(size) }
