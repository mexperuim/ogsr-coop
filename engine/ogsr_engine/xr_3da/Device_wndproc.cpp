#include "stdafx.h"
#include "XR_IOConsole.h"
#include "xr_input.h"

bool CRenderDevice::on_message(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, LRESULT& result)
{
    switch (uMsg)
    {
    case WM_SYSKEYDOWN: {
        return true;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        // a click on the game after the Windows key let the mouse go: the game has it again
        CInput::win_key_release(false);
        return (false);
    }
    case WM_ACTIVATE: {
        OnWM_Activate(wParam, lParam);
        return (false);
    }
    case WM_SETCURSOR: {
        // windowed: the title bar and edges get Windows' cursor; over the picture the game draws its own
        if (LOWORD(lParam) != HTCLIENT && !psDeviceFlags.test(rsFullscreen))
            return (false);
        SetCursor(nullptr);
        result = 1;
        return (true);
    }
    case WM_SYSCOMMAND: {
        // Prevent moving/sizing and power loss in fullscreen mode
        // a window with a title bar (rs_fullscreen off) can be dragged
        if ((wParam & 0xFFF0) == SC_MOVE && !psDeviceFlags.test(rsFullscreen))
            return (false);
        switch (wParam)
        {
        case SC_MOVE:
        case SC_SIZE:
        case SC_MAXIMIZE:
        case SC_MONITORPOWER: result = 1; return (true);
        }
        return (false);
    }
    case WM_CLOSE: {
        // the title bar's X (rs_fullscreen off) quits, as the main menu's Quit does
        if (!psDeviceFlags.test(rsFullscreen) && Console)
            Console->Execute("quit");
        result = 0;
        return (true);
    }
    }

    return (false);
}
//-----------------------------------------------------------------------------
// Name: WndProc()
// Desc: Static msg handler which passes messages to the application class.
//-----------------------------------------------------------------------------
extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam))
        return true;

    LRESULT result;
    if (Device.on_message(hWnd, uMsg, wParam, lParam, result))
        return (result);

    return (DefWindowProc(hWnd, uMsg, wParam, lParam));
}
