import QtQuick
import DevIslandNativeProtocolTests 1.0
import "../panel/full/package/contents/ui" as Island

// Reuse the actual production scene. The probe only exposes its compositor
// for a connected socketpair client; it does not implement focus or input.
Island.NativeAppHost {
    Component.onCompleted: Probe.server=compositor
}
