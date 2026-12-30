#ifndef MAP_WINDOWS_POINTER_PIN_H
#define MAP_WINDOWS_POINTER_PIN_H

#include <QPointF>

class QWindow;

// Unbounded relative mouse motion on Windows with a cursor that cannot leave
// the map, however fast the mouse is.
//
// Warping the cursor back after each move event is not enough there: it can
// travel any distance before the event is handled (one slow frame suffices),
// and a mouse capture without a pressed button gets no events over the
// windows of other programs. So the cursor could end up on another desktop
// or monitor, with nothing left to bring it back. ClipCursor() makes the
// system itself keep it inside the map between two events; from the middle of
// the map there is room for the fastest movement in every direction.
class MapWindowsPointerPin
{
public:
    MapWindowsPointerPin() = default;
    ~MapWindowsPointerPin();
    MapWindowsPointerPin(const MapWindowsPointerPin &) = delete;
    MapWindowsPointerPin &operator=(const MapWindowsPointerPin &) = delete;

    // Confines the cursor to the window (at most to its monitor) and moves it
    // to the middle. False on other platforms and without a native window.
    bool pin(QWindow *window);
    // Lets the cursor go; optionally back to where it was when pinned.
    void release(bool restore_cursor_position);
    bool isPinned() const;

    // Motion since the last call in device-independent pixels. Taken from the
    // cursor itself, not from an event: queued events with older positions
    // are never counted twice. Also renews the confinement, which Windows
    // drops without notice, and follows a moved or resized window.
    QPointF takeMotion();

private:
#ifdef Q_OS_WIN
    bool confine();

    void *native_window = nullptr; // HWND
    double device_pixel_ratio = 1.0;
    int anchor_x = 0; // physical screen pixels, like all native positions
    int anchor_y = 0;
    int restore_x = 0;
    int restore_y = 0;
#endif
};

#endif // MAP_WINDOWS_POINTER_PIN_H
