#include "stdafx.h"

#include "splash.h"

#include "resource.h"

// gdiplus.h требует макросы min/max
#define min(x, y) ((x) < (y) ? (x) : (y))
#define max(x, y) ((x) > (y) ? (x) : (y))
#include <gdiplus.h>
#undef min
#undef max

#pragma comment(lib, "gdiplus")

static IStream* CreateStreamOnResource(LPCTSTR lpName, LPCTSTR lpType)
{
    IStream* ipStream = nullptr;

    const HRSRC hrsrc = FindResource(nullptr, lpName, lpType);
    if (hrsrc == nullptr)
        return nullptr;

    const HGLOBAL hglbImage = LoadResource(nullptr, hrsrc);
    if (hglbImage == nullptr)
        return nullptr;

    const LPVOID pvSourceResourceData = LockResource(hglbImage);
    if (pvSourceResourceData == nullptr)
        return nullptr;

    const DWORD dwResourceSize = SizeofResource(nullptr, hrsrc);

    const HGLOBAL hgblResourceData = GlobalAlloc(GMEM_MOVEABLE, dwResourceSize);
    if (hgblResourceData == nullptr)
        return nullptr;

    const LPVOID pvResourceData = GlobalLock(hgblResourceData);
    if (pvResourceData == nullptr)
    {
        GlobalFree(hgblResourceData);
        return nullptr;
    }

    CopyMemory(pvResourceData, pvSourceResourceData, dwResourceSize);

    GlobalUnlock(hgblResourceData);

    if (SUCCEEDED(CreateStreamOnHGlobal(hgblResourceData, TRUE, &ipStream)))
        return ipStream;

    GlobalFree(hgblResourceData);
    return nullptr;
}

const char* c_szSplashClass = "SplashWindow";

static HWND logoWindow = nullptr;
static HWND logoOwnerWindow = nullptr;

void ShowSplash(HINSTANCE hInstance)
{
    WNDCLASS wc = {0};
    wc.lpfnWndProc = DefWindowProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = c_szSplashClass;
    RegisterClass(&wc);

    // image
    Gdiplus::GdiplusStartupInput gdipInput;
    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartup(&gdipToken, &gdipInput, nullptr);

    CHAR path[MAX_PATH];

    GetModuleFileName(nullptr, path, MAX_PATH);

    std::string splash_path{path};
    splash_path = splash_path.erase(splash_path.find_last_of('\\'), splash_path.size() - 1);
    splash_path += "\\splash.png";

    WCHAR wpath[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, splash_path.c_str(), -1, wpath, MAX_PATH);

    Gdiplus::Bitmap* img = Gdiplus::Bitmap::FromFile(wpath); // загрузка сплеша

    if (!img || img->GetLastStatus() != Gdiplus::Ok) // если картинки нет на диске, то грузим из ресурсов
    {
        delete img;
        img = nullptr;
        if (IStream* pStream = CreateStreamOnResource(MAKEINTRESOURCE(IDB_PNG1), TEXT("PNG")))
        {
            img = Gdiplus::Bitmap::FromStream(pStream);
            pStream->Release();
        }
    }

    if (!img || img->GetLastStatus() != Gdiplus::Ok)
    {
        delete img;
        Gdiplus::GdiplusShutdown(gdipToken);
        return;
    }

    // фиксируем ширину картинки
    // фиксируем высоту картинки
    const int splashWidth = (int)img->GetWidth();
    const int splashHeight = (int)img->GetHeight();

    const HWND hwndOwner = CreateWindow(c_szSplashClass, NULL, WS_POPUP, 0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    const HWND hWnd = CreateWindowEx(WS_EX_LAYERED, c_szSplashClass, nullptr, WS_POPUP, 0, 0, 0, 0, hwndOwner, nullptr, hInstance, nullptr);

    if (!hWnd)
    {
        delete img;
        Gdiplus::GdiplusShutdown(gdipToken);
        return;
    }

    const HDC hdcScreen = GetDC(nullptr);
    const HDC hDC = CreateCompatibleDC(hdcScreen);

    // UpdateLayeredWindow ожидает премультиплицированный BGRA — берём его из GDI+ напрямую
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = splashWidth;
    bmi.bmiHeader.biHeight = -splashHeight; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pvBits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &pvBits, nullptr, 0);
    const HBITMAP hbmpOld = (HBITMAP)SelectObject(hDC, hBmp);

    // рисуем картиночку
    Gdiplus::BitmapData bd;
    Gdiplus::Rect rcLock(0, 0, splashWidth, splashHeight);
    if (pvBits && img->LockBits(&rcLock, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &bd) == Gdiplus::Ok)
    {
        for (int y = 0; y < splashHeight; y++)
            memcpy((BYTE*)pvBits + y * splashWidth * 4, (BYTE*)bd.Scan0 + y * bd.Stride, splashWidth * 4);
        img->UnlockBits(&bd);
    }

    delete img;
    Gdiplus::GdiplusShutdown(gdipToken);

    // alpha
    BLENDFUNCTION blend = {0};
    blend.BlendOp = AC_SRC_OVER;
    blend.AlphaFormat = AC_SRC_ALPHA;
    blend.SourceConstantAlpha = 255;

    SIZE sizeWnd = {splashWidth, splashHeight};

    POINT ptPos = {0, 0};
    POINT ptSrc = {0, 0};

    if (const HWND hDT = GetDesktopWindow())
    {
        RECT rcDT;
        GetWindowRect(hDT, &rcDT);
        ptPos.x = (rcDT.right - splashWidth) / 2;
        ptPos.y = (rcDT.bottom - splashHeight) / 2;
    }

    UpdateLayeredWindow(hWnd, hdcScreen, &ptPos, &sizeWnd, hDC, &ptSrc, 0, &blend, LWA_ALPHA);

    // COOP: the logo stays a normal window - you can switch away while the game starts (-focus_on_load: on top)
    const HWND logoInsertPos = (IsDebuggerPresent() || !strstr(GetCommandLineA(), "-focus_on_load")) ? HWND_NOTOPMOST : HWND_TOPMOST;

    // mmccxvii: захардкорил размер битмапа, чтобы не было бага, связанного с увеличенным масштабом интерфейса винды
    SetWindowPos(hWnd, logoInsertPos, 0, 0, splashWidth, splashHeight, SWP_NOMOVE | SWP_SHOWWINDOW);

    // delete temporary objects
    hBmp = (HBITMAP)SelectObject(hDC, hbmpOld);
    DeleteObject(hBmp);

    DeleteDC(hDC);
    ReleaseDC(nullptr, hdcScreen);

    logoOwnerWindow = hwndOwner;
    logoWindow = hWnd;
}

void HideSplash()
{
    // Destroy LOGO
    if (logoWindow)
    {
        DestroyWindow(logoWindow);
        logoWindow = nullptr;
    }
    if (logoOwnerWindow)
    {
        DestroyWindow(logoOwnerWindow);
        logoOwnerWindow = nullptr;
    }
}