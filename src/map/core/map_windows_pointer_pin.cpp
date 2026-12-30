#include "map/core/map_windows_pointer_pin.h"

#ifdef Q_OS_WIN

#include <QWindow>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace
{
// The cursor belongs to the program in front. Never confine it for a map in
// the background: that would trap it while another program is used.
bool ownProcessInForeground()
{
    const HWND foreground = GetForegroundWindow();
    if (foreground == nullptr)
        return false;
    DWORD process = 0;
    GetWindowThreadProcessId(foreground, &process);
    return process == GetCurrentProcessId();
}
}

MapWindowsPointerPin::~MapWindowsPointerPin()
{
    release(false);
}

bool MapWindowsPointerPin::pin(QWindow *window)
{
    release(false);
    if (window == nullptr || window->handle() == nullptr || !ownProcessInForeground())
        return false;
    POINT cursor{};
    if (!GetCursorPos(&cursor))
        return false;
    this->native_window = reinterpret_cast<void *>(window->winId());
    this->device_pixel_ratio = window->devicePixelRatio() > 0.0 ? window->devicePixelRatio() : 1.0;
    this->restore_x = cursor.x;
    this->restore_y = cursor.y;
    if (confine())
        return true;
    this->native_window = nullptr;
    return false;
}

bool MapWindowsPointerPin::confine()
{
    const HWND window = static_cast<HWND>(this->native_window);
    RECT client{};
    if (!IsWindow(window) || !GetClientRect(window, &client))
        return false;
    POINT top_left{client.left, client.top};
    POINT bottom_right{client.right, client.bottom};
    if (!ClientToScreen(window, &top_left) || !ClientToScreen(window, &bottom_right))
        return false;
    RECT allowed{top_left.x, top_left.y, bottom_right.x, bottom_right.y};
    // A window may reach over the edge of a monitor.
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor))
    {
        RECT visible{};
        if (IntersectRect(&visible, &allowed, &monitor.rcMonitor))
            allowed = visible;
    }
    if (allowed.right - allowed.left < 3 || allowed.bottom - allowed.top < 3)
        return false;

    // First the confinement, then the move: no gap in which it could escape.
    if (!ClipCursor(&allowed))
        return false;
    const int middle_x = int(allowed.left + (allowed.right - allowed.left) / 2);
    const int middle_y = int(allowed.top + (allowed.bottom - allowed.top) / 2);
    // Only when it has moved: every SetCursorPos() makes a new move event.
    POINT cursor{};
    const bool already_there = GetCursorPos(&cursor) && cursor.x == middle_x && cursor.y == middle_y;
    if (!already_there && !SetCursorPos(middle_x, middle_y))
    {
        ClipCursor(nullptr);
        return false;
    }
    this->anchor_x = middle_x;
    this->anchor_y = middle_y;
    return true;
}

void MapWindowsPointerPin::release(bool restore_cursor_position)
{
    if (this->native_window == nullptr)
        return;
    this->native_window = nullptr;
    // In the background Windows has already dropped the confinement, and a
    // new one may belong to the program in front.
    if (!ownProcessInForeground())
        return;
    ClipCursor(nullptr);
    if (restore_cursor_position)
        SetCursorPos(this->restore_x, this->restore_y);
}

bool MapWindowsPointerPin::isPinned() const
{
    return this->native_window != nullptr;
}

QPointF MapWindowsPointerPin::takeMotion()
{
    if (this->native_window == nullptr || !ownProcessInForeground())
        return QPointF();
    POINT cursor{};
    if (!GetCursorPos(&cursor))
        return QPointF(); // locked screen
    const QPointF motion(double(cursor.x - this->anchor_x) / this->device_pixel_ratio,
                         double(cursor.y - this->anchor_y) / this->device_pixel_ratio);
    confine();
    return motion;
}

#else

MapWindowsPointerPin::~MapWindowsPointerPin() = default;
bool MapWindowsPointerPin::pin(QWindow *) { return false; }
void MapWindowsPointerPin::release(bool) {}
bool MapWindowsPointerPin::isPinned() const { return false; }
QPointF MapWindowsPointerPin::takeMotion() { return QPointF(); }

#endif
