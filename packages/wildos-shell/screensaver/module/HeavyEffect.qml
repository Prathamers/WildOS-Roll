import QtQuick
import WildOS.ScreenSavers

// A shader that works too hard per pixel to be drawn at the full size of a
// 4K screen on every graphics card. It is drawn at 2.6 million pixels at the
// most and scaled up from there. A preview is drawn larger than it is and
// scaled down, so its stars are as small as they would be on a screen.
ShaderEffect {
    id: effect

    property bool small: false

    DeviceScale {
        id: device
    }

    readonly property real wide: Math.max(1, width * device.ratio)
    readonly property real high: Math.max(1, height * device.ratio)
    readonly property real factor: small ? Math.max(1, 540 / Math.min(wide, high)) : Math.min(1, Math.sqrt(2.6e6 / (wide * high)))

    // The shader's own size, in pixels.
    property size size: Qt.size(Math.round(wide * factor), Math.round(high * factor))

    layer.enabled: factor !== 1
    layer.textureSize: size
    layer.smooth: true
    layer.mipmap: small
}
