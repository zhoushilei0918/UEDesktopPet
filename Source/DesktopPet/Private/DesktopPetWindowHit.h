#pragma once
#include "Windows/WindowsHWrapper.h"

namespace DesktopPetWindowHit
{
    inline bool CanReceivePointer(HWND Window, POINT Point)
    {
        RECT Rect{};
        if (!IsWindowVisible(Window) || !IsWindowEnabled(Window) || IsIconic(Window) ||
            !GetWindowRect(Window, &Rect) || !PtInRect(&Rect, Point)) return false;
        const HWND Hit = GetAncestor(WindowFromPoint(Point), GA_ROOT);
        if (Hit == Window) return true;
        // A transparent pet may be skipped by WindowFromPoint. A hit below the pet is
        // valid; a foreign window above it blocks input. Never change Z order to test.
        for (HWND Above = GetWindow(Window, GW_HWNDPREV); Above; Above = GetWindow(Above, GW_HWNDPREV))
            if (Above == Hit) return false;
        return Hit != nullptr;
    }
}
