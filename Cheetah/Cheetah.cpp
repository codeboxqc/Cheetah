/*
******************  This software uses FFmpeg licensed under the GPL.******************************
 * Copyright [2025] [codeboxqc]
 *
 * This file is part of  cheetah .
 *
 * cheetah is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * cheetah is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with [Program Name].  If not, see <https://www.gnu.org/licenses/>.
 */





/*
 License-safe FFmpeg feature set (vcpkg)

 vcpkg install ffmpeg[webp,nvcodec,amf,qsv,gpl]:x64-windows
 vcpkg install ffmpeg[vpx,opus,vorbis,webp,nvcodec,amf,qsv,gpl]:x64-windows --recurse

Goal
✔ Public redistribution allowed
✔ NVIDIA / AMD / Intel GPU acceleration
✔ WebP(animated WebP)
✔ Common modern codecs
✔ Safe for GitHub& commercial use
🔹 Video codecs (encode + decode)
H.264 (x264 + GPU)
H.265 / HEVC (x265 + GPU)
AV1 (GPU where available)
VP8 / VP9
MPEG-2 / MPEG-4
Webm (animated)
🔹 Audio codecs
AAC (native FFmpeg encoder)
MP3
Opus
Vorbis
FLAC
WAV / PCM
🔹 Containers
MP4
MKV
MOV
AVI
WEBM

C:\vcpkg>vcpkg list | findstr ffmpeg
C:\vcpkg>vcpkg list | findstr ffmpeg
ffmpeg:x64-windows                                7.1.2#3             A library to decode, encode, transcode, mux, dem...
ffmpeg[amf]:x64-windows                                               AMD AMF codec support
ffmpeg[avcodec]:x64-windows                                           Build the avcodec library
ffmpeg[avdevice]:x64-windows                                          Build the avdevice library
ffmpeg[avfilter]:x64-windows                                          Build the avfilter library
ffmpeg[avformat]:x64-windows                                          Build the avformat library
ffmpeg[gpl]:x64-windows                                               Allow use of GPL code, the resulting libs and bi...
ffmpeg[nvcodec]:x64-windows                                           Nvidia video decoding/encoding acceleration
ffmpeg[qsv]:x64-windows                                               Intel QSV Codec
ffmpeg[swresample]:x64-windows                                        Build the swresample library
ffmpeg[swscale]:x64-windows                                           Build the swscale library
ffmpeg[webp]:x64-windows                                              WebP encoding via libwebp
*/
 





//☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️
/*
License Not safe FFmpeg pivate use only 
 What we must NOT use (license reasons)
Feature	Reason
nonfree	Prohibits redistribution
libfdk - aac	Non - free
Some Dolby encoders	Non - free

vcpkg install ffmpeg[webp,amf,nvcodec,qsv,gpl,nonfree]:x64-windows --recurse //personal use only

NO Public redistribution allowed
NO NVIDIA / AMD / Intel GPU acceleration
NO WebP(animated WebP)
NO Common modern codecs
NO Safe for GitHub& commercial use
NO If you modify FFmpeg
You must publish your changes
NO You CAN sell your app
NO You CAN publish binaries
NO You CAN host on GitHub
 */
 //☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️🦠☣️☠️


// 
//vcpkg list | findstr ffmpeg
//You should NOT see: nonfree libfdk_aac




#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN

#ifndef GET_X_LPARAM
#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#endif
#ifndef GET_Y_LPARAM
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))
#endif

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <objidl.h>
#include <string>
#include <thread>
#include <mutex>
#include <atomic>
#include <dwmapi.h>
#include <algorithm> 
#include <gdiplus.h>
#include <memory>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "resource.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "User32.lib")

#define WM_USER_PROGRESS (WM_USER + 100)

// =============================================================================
// GLOBAL STATE & STRUCTURES
// =============================================================================

struct ProgressData {
    int64_t currentFrame = 0;
    int64_t totalFrames = 0;
    double fps = 0.0;
    int64_t elapsedMs = 0;
    int64_t fileSizeBytes = 0;
    bool isEncoding = false;
};

static ProgressData g_progress;
static std::mutex g_progressMutex;

// C-Linkage Exports from transcoding.c
extern "C" void set_output_format(int format);
extern "C" void set_progress_callback(void(*callback)(int64_t, int64_t, double, int64_t, int64_t));
extern "C" int transcode_main(int argc, char** argv);
extern "C" void set_encoding_option(int option);
extern "C" void request_transcode_cancel(void);
extern "C" void reset_transcode_cancel(void);

// Encoding Options
static int g_selectedEncodingOption = 2; // Default: H.264 High Quality

struct EncodingButton {
    RECT rect;
    const wchar_t* label;
    int option;
};

EncodingButton g_encodingButtons[] = {
    { {373, 310, 407, 340}, L"H.265\nArch.", 1 },
    { {373, 360, 407, 390}, L"H.264\nHigh", 2 },
    { {373, 410, 407, 440}, L"H.264\nBalance", 3 },
    { {373, 460, 407, 490}, L"H.264\nSmall", 4 }
};

// Output Formats
typedef enum {
    FORMAT_MP4 = 1,
    FORMAT_MKV = 2,
    FORMAT_WEBM = 3,
    FORMAT_MOV = 4
} OutputFormat;

static OutputFormat g_selectedFormat = FORMAT_MP4;

struct FormatButton {
    RECT rect;
    const wchar_t* label;
    OutputFormat format;
    const wchar_t* extension;
};

FormatButton g_formatButtons[] = {
    { {175, 570, 207 , 600 }, L"MP4",  FORMAT_MP4,  L".mp4" },
    { {220, 568, 252 , 598}, L"MKV",  FORMAT_MKV,  L".mkv" },
    { {265, 564, 295 , 594}, L"WebM", FORMAT_WEBM, L".webm" },
    { {308, 560, 340,  590}, L"MOV",  FORMAT_MOV,  L".mov" }
};

// UI Constants
const int DESIGN_X = 450 + 30;
const int DESIGN_Y = 650;
#define TIMER_ID 1
#define TIMER_BOB 2
#define TIMER_MINI 3
#define TIMER_FLOAT 4

// Graphics Resources
struct ImageData {
    unsigned char* data = nullptr;
    int width = 0;
    int height = 0;
    int channels = 0;
};

ImageData g_backgroundImg{};
HBITMAP   g_hBackgroundBitmap = nullptr;

std::wstring g_status = L"Drop a video file here to convert to MP4...";
std::mutex   g_statusMutex;
std::atomic<bool> g_windowAlive{ true };
std::atomic<bool> g_isTranscoding{ false };
std::thread  g_workerThread;
HWND         g_mainHwnd = nullptr;

// Cached GDI resources (created once in WM_CREATE, freed in WM_DESTROY)
static HDC     g_memDC = nullptr;
static HBITMAP g_memBitmap = nullptr;
static HBITMAP g_oldMemBitmap = nullptr;
static HFONT   g_fontStatus = nullptr;
static HFONT   g_fontEncNormal = nullptr;
static HFONT   g_fontEncBold = nullptr;
static HFONT   g_fontFmtNormal = nullptr;
static HFONT   g_fontFmtBold = nullptr;
static HFONT   g_fontProgTitle = nullptr;
static HFONT   g_fontProgStats = nullptr;

int glowIntensity = 0;
bool glowIncreasing = true;

using namespace Gdiplus;
ULONG_PTR gdiplusToken;
Image* pImage = nullptr; // Car
Image* b1 = nullptr;     // Wheel 1
Image* b2 = nullptr;     // Wheel 2
Image* led1 = nullptr;
Image* led2 = nullptr;
Image* mled1 = nullptr;
Image* mled2 = nullptr;

bool miniled = 0;
bool statusled = 0;
int mx = 0, my = 0;
int ix1 = 0, iy1 = 0;

// =============================================================================
// HELPER FUNCTIONS
// =============================================================================

const wchar_t* GetFormatExtension(OutputFormat format) {
    switch (format) {
    case FORMAT_MP4:  return L".mp4";
    case FORMAT_MKV:  return L".mkv";
    case FORMAT_WEBM: return L".webm";
    case FORMAT_MOV:  return L".mov";
    default:          return L".mp4";
    }
}

extern "C" void progress_callback(int64_t current, int64_t total,
    double fps, int64_t elapsed, int64_t size)
{
    {
        std::lock_guard<std::mutex> lock(g_progressMutex);
        g_progress.currentFrame = current;
        g_progress.totalFrames = total;
        g_progress.fps = fps;
        g_progress.elapsedMs = elapsed;
        g_progress.fileSizeBytes = size;
        g_progress.isEncoding = true;
    }
    if (g_windowAlive && g_mainHwnd) {
        PostMessage(g_mainHwnd, WM_USER_PROGRESS, 0, 0);
    }
}

std::wstring FormatTime(int64_t milliseconds) {
    int64_t seconds = milliseconds / 1000;
    int64_t minutes = seconds / 60;
    int64_t hours = minutes / 60;
    seconds %= 60;
    minutes %= 60;
    wchar_t buffer[32];
    swprintf_s(buffer, L"%02lld:%02lld:%02lld", hours, minutes, seconds);
    return buffer;
}

std::wstring FormatFileSize(int64_t bytes) {
    if (bytes < 1024) return std::to_wstring(bytes) + L" B";
    if (bytes < 1024 * 1024) return std::to_wstring(bytes / 1024) + L" KB";
    if (bytes < 1024 * 1024 * 1024) {
        double mb = bytes / (1024.0 * 1024.0);
        wchar_t buffer[32];
        swprintf_s(buffer, L"%.1f MB", mb);
        return buffer;
    }
    double gb = bytes / (1024.0 * 1024.0 * 1024.0);
    wchar_t buffer[32];
    swprintf_s(buffer, L"%.2f GB", gb);
    return buffer;
}

void FreeImage(ImageData& image) {
    if (image.data) {
        stbi_image_free(image.data);
        image.data = nullptr;
    }
}

ImageData LoadImageFromResource(UINT id, LPCWSTR type = L"PNG") {
    ImageData result = {};
    HRSRC hResource = FindResource(nullptr, MAKEINTRESOURCE(id), type);
    if (!hResource) return result;
    HGLOBAL hGlobal = LoadResource(nullptr, hResource);
    if (!hGlobal) return result;
    void* pResourceData = LockResource(hGlobal);
    DWORD resourceSize = SizeofResource(nullptr, hResource);
    if (!pResourceData || !resourceSize) return result;

    result.data = stbi_load_from_memory((const unsigned char*)pResourceData, resourceSize, &result.width, &result.height, &result.channels, 4);
    if (result.data) result.channels = 4;
    return result;
}

void ConvertRGBAToBGRA(unsigned char* data, int width, int height) {
    for (int i = 0; i < width * height; ++i) {
        unsigned char* p = data + i * 4;
        std::swap(p[0], p[2]); // R <-> B
    }
}

HBITMAP CreateBitmapFromData(HDC hdc, unsigned char* data, int width, int height) {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* pBits = nullptr;
    HBITMAP hBitmap = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
    if (hBitmap && pBits && data) {
        memcpy(pBits, data, width * height * 4);
    }
    return hBitmap;
}

void SetStatus(const std::wstring& newStatus) {
    std::lock_guard<std::mutex> lock(g_statusMutex);
    g_status = newStatus;
}

std::wstring GetStatus() {
    std::lock_guard<std::mutex> lock(g_statusMutex);
    return g_status;
}

static int TranscodeWithExceptionHandling(int argc, char** argv, DWORD* pExceptionCode) {
    __try {
        return transcode_main(argc, argv);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        *pExceptionCode = GetExceptionCode();
        return -1;
    }
}





// =============================================================================
// FLOATING ICON FUNCTIONS
// =============================================================================




 
//
//
//
// Add near other global variables
Image* floatingIcon = nullptr;
int iconX = 100, iconY = 100;
int iconSpeedX = 2, iconSpeedY = 2;
bool iconVisible = true;
RECT iconRect = { 0, 0, 40, 40 };
bool mouseOverIcon = false;
 


void DrawFloatingIcon(HDC hdc) {
    if (!iconVisible || !floatingIcon) return;

    Graphics graphics(hdc);

    // Draw glow effect when mouse is over
    if (mouseOverIcon) {
        //SolidBrush glowBrush(Color(80, 200+rand()%25, 200 + rand() % 25, 100));
       // graphics.FillEllipse(&glowBrush, iconX  , iconY  , 38, 38);
    }

    // Draw the icon
    graphics.DrawImage(floatingIcon, iconX, iconY, 40, 40);
}

void UpdateFloatingIcon() {
    if (!iconVisible) return;

    // Move the icon
    iconX += iconSpeedX;
    iconY += iconSpeedY;

    // Simple bounce logic
    if (iconX <= 0 || iconX >= DESIGN_X - 40) {
        iconSpeedX = -iconSpeedX;
        iconX = max(0, min(iconX, DESIGN_X - 40));
    }
    if (iconY <= 0 || iconY >= DESIGN_Y - 40) {
        iconSpeedY = -iconSpeedY;
        iconY = max(0, min(iconY, DESIGN_Y - 40));
    }

    // Update rectangle
    iconRect = { iconX, iconY, iconX + 40, iconY + 40 };
}

void OpenURLFromIcon() {
    ShellExecuteW(nullptr, L"open", L"https://paradox.ovh/", nullptr, nullptr, SW_SHOWNORMAL);
    // iconVisible = false; // Optional: hide after click
}




// =============================================================================
// DRAWING FUNCTIONS
// =============================================================================

void DrawProgressMeter(HDC memDC, int x, int y, int width, int height) {
    std::lock_guard<std::mutex> lock(g_progressMutex);
    if (!g_progress.isEncoding) return;

    HBRUSH bgBrush = CreateSolidBrush(RGB(30, 30, 35));
    HPEN borderPen = CreatePen(PS_SOLID, 2, RGB(80, 80, 90));
    HPEN oldPen = (HPEN)SelectObject(memDC, borderPen);
    HBRUSH oldBrush = (HBRUSH)SelectObject(memDC, bgBrush);
    RoundRect(memDC, x, y, x + width, y + height, 10, 10);
    SelectObject(memDC, oldPen);
    SelectObject(memDC, oldBrush);
    DeleteObject(borderPen);
    DeleteObject(bgBrush);

    int barX = x + 10, barY = y + 10, barWidth = width - 20, barHeight = 25;
    HBRUSH barBgBrush = CreateSolidBrush(RGB(50, 50, 55));
    RECT barBgRect = { barX, barY, barX + barWidth, barY + barHeight };
    FillRect(memDC, &barBgRect, barBgBrush);
    DeleteObject(barBgBrush);

    if (g_progress.totalFrames > 0) {
        double progress = (double)g_progress.currentFrame / g_progress.totalFrames;
        int fillWidth = (int)(barWidth * progress);
        HBRUSH progressBrush = CreateSolidBrush(RGB(0, 180, 255));
        RECT progressRect = { barX, barY, barX + fillWidth, barY + barHeight };
        FillRect(memDC, &progressRect, progressBrush);
        DeleteObject(progressBrush);

        wchar_t percentText[16];
        swprintf_s(percentText, L"%d%%", (int)(progress * 100));
        SetTextColor(memDC, RGB(255, 255, 255));
        SetBkMode(memDC, TRANSPARENT);
        HFONT hOldFont = g_fontProgTitle ? (HFONT)SelectObject(memDC, g_fontProgTitle) : nullptr;
        RECT textRect = { barX, barY, barX + barWidth, barY + barHeight };
        DrawTextW(memDC, percentText, -1, &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (hOldFont) SelectObject(memDC, hOldFont);
    }

    int statsY = barY + barHeight + 15;
    SetTextColor(memDC, RGB(200, 200, 200));
    SetBkMode(memDC, TRANSPARENT);
    HFONT hOldStatsFont = g_fontProgStats ? (HFONT)SelectObject(memDC, g_fontProgStats) : nullptr;

    wchar_t frameText[64];
    swprintf_s(frameText, L"Frame: %lld / %lld", g_progress.currentFrame, g_progress.totalFrames);
    TextOutW(memDC, x + 15, statsY, frameText, (int)wcslen(frameText));

    wchar_t fpsText[32];
    swprintf_s(fpsText, L"FPS: %.1f", g_progress.fps);
    TextOutW(memDC, x + 15, statsY + 20, fpsText, (int)wcslen(fpsText));

    std::wstring elapsedStr = L"Time: " + FormatTime(g_progress.elapsedMs);
    TextOutW(memDC, x + 15, statsY + 40, elapsedStr.c_str(), (int)elapsedStr.length());

    if (g_progress.fps > 0 && g_progress.totalFrames > g_progress.currentFrame) {
        int64_t remainingFrames = g_progress.totalFrames - g_progress.currentFrame;
        int64_t remainingMs = (int64_t)((remainingFrames / g_progress.fps) * 1000);
        std::wstring remainingStr = L"ETA: " + FormatTime(remainingMs);
        TextOutW(memDC, x + 200, statsY, remainingStr.c_str(), (int)remainingStr.length());
    }

    std::wstring sizeStr = L"Size: " + FormatFileSize(g_progress.fileSizeBytes);
    TextOutW(memDC, x + 200, statsY + 20, sizeStr.c_str(), (int)sizeStr.length());

    if (hOldStatsFont) SelectObject(memDC, hOldStatsFont);
}

void DrawRotatedImage(Graphics& graphics, Image* pImage, float x, float y, float angle) {
    if (!pImage) return;
    Matrix oldMatrix;
    graphics.GetTransform(&oldMatrix);
    float w = (float)pImage->GetWidth();
    float h = (float)pImage->GetHeight();
    float pivotX = x + w / 2.0f;
    float pivotY = y + h / 2.0f;
    Matrix transform;
    transform.Translate(pivotX, pivotY);
    transform.Rotate(angle);
    transform.Translate(-pivotX, -pivotY);
    graphics.SetTransform(&transform);
    graphics.DrawImage(pImage, x, y, w, h);
    graphics.SetTransform(&oldMatrix);
}

void DrawEncodingButton(HDC hdc, EncodingButton& btn, bool selected) {
    HPEN pen = CreatePen(PS_SOLID, 2, selected ? RGB(254, 244, 100) : RGB(255, 80, 80));
    HBRUSH brush = CreateSolidBrush(selected ? RGB(233, 157, 53) : RGB(146, 83, 82));
    HPEN oldPen = (HPEN)SelectObject(hdc, pen);
    HBRUSH oldBrush = (HBRUSH)SelectObject(hdc, brush);
    RoundRect(hdc, btn.rect.left, btn.rect.top, btn.rect.right, btn.rect.bottom, 10, 10);
    SetTextColor(hdc, selected ? RGB(255, 255, 255) : RGB(20, 20, 20));
    SetBkMode(hdc, TRANSPARENT);
    HFONT hFont = selected ? g_fontEncBold : g_fontEncNormal;
    HFONT hOldFont = hFont ? (HFONT)SelectObject(hdc, hFont) : nullptr;
    DrawTextW(hdc, btn.label, -1, &btn.rect, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
    if (hOldFont) SelectObject(hdc, hOldFont);
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBrush);
    DeletePen(pen);
    DeleteObject(brush);
}

void DrawFormatButton(HDC hdc, FormatButton& btn, bool selected) {
    HPEN pen = CreatePen(PS_SOLID, 2, selected ? RGB(0, 255, 0) : RGB(100, 100, 100));
    HBRUSH brush = CreateSolidBrush(selected ? RGB(50, 150, 50) : RGB(40, 40, 45));
    HPEN oldPen = (HPEN)SelectObject(hdc, pen);
    HBRUSH oldBrush = (HBRUSH)SelectObject(hdc, brush);
    RoundRect(hdc, btn.rect.left, btn.rect.top, btn.rect.right, btn.rect.bottom, 8, 8);
    SetTextColor(hdc, RGB(255, 255, 255));
    SetBkMode(hdc, TRANSPARENT);
    HFONT hFont = selected ? g_fontFmtBold : g_fontFmtNormal;
    HFONT hOldFont = hFont ? (HFONT)SelectObject(hdc, hFont) : nullptr;
    DrawTextW(hdc, btn.label, -1, &btn.rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (hOldFont) SelectObject(hdc, hOldFont);
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBrush);
    DeletePen(pen);
    DeleteObject(brush);
}

void LoadPNGImage(HWND hwnd, UINT id, Image** img) {
    HRSRC res = FindResource(nullptr, MAKEINTRESOURCE(id), L"PNG");
    if (!res) return;
    HGLOBAL mem = LoadResource(nullptr, res);
    if (!mem) return;
    void* data = LockResource(mem);
    DWORD size = SizeofResource(nullptr, res);
    if (!data || size == 0) return;
    HGLOBAL hGlobal = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!hGlobal) return;
    void* pBuffer = GlobalLock(hGlobal);
    if (!pBuffer) {
        GlobalFree(hGlobal);
        return;
    }
    memcpy(pBuffer, data, size);
    GlobalUnlock(hGlobal);
    IStream* stream = nullptr;
    if (SUCCEEDED(CreateStreamOnHGlobal(hGlobal, TRUE, &stream))) {
        if (*img) delete *img;
        *img = new Image(stream);
        stream->Release();
    }
    else {
        GlobalFree(hGlobal);
    }
}

// =============================================================================
// WINDOW PROCEDURE
// =============================================================================

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    RECT buttonRect = { 404, 10, 447, 53 };
    RECT ROAD1 = { 6, 33, 6 + 234, 33 + 238 };
    RECT ROAD2 = { 236, 46, 236 + 233, 46 + 223 };
    RECT LED1 = { 89,  531, 91 + 14,  531 + 13 };
    RECT LED2 = { 120, 530, 121 + 14, 530 + 13 };
    RECT MLED1 = { 78,  428, 78 + 8,  428 + 8 };
    RECT MLED2 = { 92, 427, 92 + 8, 427 + 8 };

    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_TIMER: {

        if (wParam == TIMER_FLOAT && iconVisible) {
            RECT oldRect = { iconX - 2, iconY - 2, iconX + 42, iconY + 42 };
            UpdateFloatingIcon();
            RECT newRect = { iconX - 2, iconY - 2, iconX + 42, iconY + 42 };
            InvalidateRect(hwnd, &oldRect, FALSE);
            InvalidateRect(hwnd, &newRect, FALSE);
        }

        if (wParam == TIMER_MINI) {
            InvalidateRect(hwnd, &MLED1, FALSE);
            InvalidateRect(hwnd, &MLED2, FALSE);
            miniled = !miniled;
        }
        if (wParam == TIMER_BOB) {
            RECT a1 = { ROAD1.left - 2, ROAD1.top - 2, ROAD1.right + 2, ROAD1.bottom + 2 };
            InvalidateRect(hwnd, &a1, FALSE);
            RECT a2 = { ROAD2.left - 2, ROAD2.top - 2, ROAD2.right + 2, ROAD2.bottom + 2 };
            InvalidateRect(hwnd, &a2, FALSE);
            InvalidateRect(hwnd, &LED1, FALSE);
            InvalidateRect(hwnd, &LED2, FALSE);
            statusled = !statusled;
        }
        else if (wParam == TIMER_ID) {
            if (glowIncreasing) {
                glowIntensity += 2;
                if (glowIntensity >= 60) glowIncreasing = false;
            }
            else {
                glowIntensity -= 2;
                if (glowIntensity <= 20) glowIncreasing = true;
            }
            RECT textRect = { 191, 314, 340, 513 };
            InvalidateRect(hwnd, &textRect, FALSE);
            if (g_progress.isEncoding) {
                RECT progressRect = { 1, 570, 462, 642 };
                InvalidateRect(hwnd, &progressRect, FALSE);
            }
        }
        return 0;
    }

    case WM_USER_PROGRESS: {
        RECT r = { 1, 570, 462, 642 };
        InvalidateRect(hwnd, &r, FALSE);
        return 0;
    }

    case WM_CREATE: {
        g_mainHwnd = hwnd;
        DragAcceptFiles(hwnd, TRUE);
        SetTimer(hwnd, TIMER_ID, 33, nullptr);
        SetTimer(hwnd, TIMER_BOB, 33, nullptr);
        SetTimer(hwnd, TIMER_MINI, 200, nullptr);
        SetTimer(hwnd, TIMER_FLOAT, 33, nullptr);

        GdiplusStartupInput gdiplusStartupInput;
        GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

        LoadPNGImage(hwnd, IDB_PNG1, &pImage);
        LoadPNGImage(hwnd, IDB_PNG3, &b1);
        LoadPNGImage(hwnd, IDB_PNG4, &b2);
        LoadPNGImage(hwnd, IDB_PNG5, &led1);
        LoadPNGImage(hwnd, IDB_PNG6, &led2);
        LoadPNGImage(hwnd, IDB_PNG7, &mled1);
        LoadPNGImage(hwnd, IDB_PNG8, &mled2);
        LoadPNGImage(hwnd, IDB_PNG9, &floatingIcon);

        // Create cached fonts and backbuffer DC once
        HDC hdc = GetDC(hwnd);
        g_memDC = CreateCompatibleDC(hdc);
        g_memBitmap = CreateCompatibleBitmap(hdc, DESIGN_X, DESIGN_Y);
        g_oldMemBitmap = (HBITMAP)SelectObject(g_memDC, g_memBitmap);

        auto makeFont = [](int height, int weight, int escapement, const wchar_t* face) -> HFONT {
            LOGFONTW lf = {};
            lf.lfHeight = height;
            lf.lfWeight = weight;
            lf.lfEscapement = escapement;
            lf.lfOrientation = escapement;
            lf.lfQuality = CLEARTYPE_QUALITY;
            wcscpy_s(lf.lfFaceName, face);
            return CreateFontIndirectW(&lf);
        };
        g_fontStatus    = makeFont(16, FW_NORMAL, -30, L"Arial");
        g_fontEncNormal = makeFont(14, FW_NORMAL, 0,   L"Arial");
        g_fontEncBold   = makeFont(14, FW_BOLD,   0,   L"Arial");
        g_fontFmtNormal = makeFont(12, FW_NORMAL, 0,   L"Arial");
        g_fontFmtBold   = makeFont(12, FW_BOLD,   0,   L"Arial");
        g_fontProgTitle = makeFont(16, FW_BOLD,   0,   L"Arial");
        g_fontProgStats = makeFont(14, FW_NORMAL, 0,   L"Consolas");

        g_backgroundImg = LoadImageFromResource(IDB_PNG2, L"PNG");
        if (g_backgroundImg.data) {
            ConvertRGBAToBGRA(g_backgroundImg.data, g_backgroundImg.width, g_backgroundImg.height);
            g_hBackgroundBitmap = CreateBitmapFromData(hdc, g_backgroundImg.data, g_backgroundImg.width, g_backgroundImg.height);
        }
        else {
            SetStatus(L"Failed to load interface.png");
        }
        ReleaseDC(hwnd, hdc);
        return 0;
    }

    case WM_DROPFILES: {
        HDROP hDrop = (HDROP)wParam;
        UINT len = DragQueryFileW(hDrop, 0, nullptr, 0);
        if (len == 0) {
            DragFinish(hDrop);
            return 0;
        }
        std::wstring input(len, L'\0');
        DragQueryFileW(hDrop, 0, &input[0], len + 1);
        DragFinish(hDrop);

        if (g_isTranscoding.load()) {
            SetStatus(L"Conversion in progress...\nPlease wait");
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        DWORD attrs = GetFileAttributesW(input.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            SetStatus(L"Please drop a valid video file");
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        size_t dotPos = input.find_last_of(L'.');
        std::wstring ext = (dotPos != std::wstring::npos) ? input.substr(dotPos) : L"";
        for (wchar_t& c : ext) c = towlower(c);

        const wchar_t* image_extensions[] = { L".png", L".jpg", L".jpeg", L".bmp", L".gif", L".tiff", L".tif", L".ico", L".svg", nullptr };
        for (int i = 0; image_extensions[i]; i++) {
            if (ext == image_extensions[i]) {
                SetStatus(L"This is an IMAGE file\n\nCheetah converts VIDEO files");
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }

        std::wstring baseFilename = (dotPos != std::wstring::npos) ? input.substr(0, dotPos) : input;
        std::wstring output = baseFilename + L"_converted" + GetFormatExtension(g_selectedFormat);

        SetStatus(L"Starting conversion...\n" + input);
        InvalidateRect(hwnd, nullptr, FALSE);

        if (g_workerThread.joinable()) {
            g_workerThread.join();
        }
        g_isTranscoding = true;
        reset_transcode_cancel();
        int encOption = g_selectedEncodingOption;
        OutputFormat outFormat = g_selectedFormat;

        g_workerThread = std::thread([hwnd, input, output, encOption, outFormat]() {
            {
                std::lock_guard<std::mutex> lock(g_progressMutex);
                g_progress = ProgressData();
                g_progress.isEncoding = true;
            }

            set_progress_callback(progress_callback);

            auto to_utf8 = [](const std::wstring& wstr) -> std::string {
                if (wstr.empty()) return {};
                int u8len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
                if (u8len <= 1) return {};
                std::string str(u8len - 1, 0);
                WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &str[0], u8len, nullptr, nullptr);
                return str;
            };

            std::string input_utf8 = to_utf8(input);
            std::string output_utf8 = to_utf8(output);
            std::string prog = "transcode";
            char* argv[3] = { &prog[0], &input_utf8[0], &output_utf8[0] };

            if (g_windowAlive) PostMessage(hwnd, WM_USER + 1, 0, 0);

            set_encoding_option(encOption);
            set_output_format(outFormat);

            DWORD exceptionCode = 0;
            int result = TranscodeWithExceptionHandling(3, argv, &exceptionCode);

            if (exceptionCode != 0) {
                SetStatus(L"CRASHED!\nCode: 0x" + std::to_wstring(exceptionCode));
            }
            else if (result == 0) {
                HANDLE hFile = CreateFileW(output.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hFile != INVALID_HANDLE_VALUE) {
                    LARGE_INTEGER size{}; GetFileSizeEx(hFile, &size); CloseHandle(hFile);
                    SetStatus(L"Success!\n\n" + output + L"\nSize: " + FormatFileSize(size.QuadPart));
                }
                else {
                    SetStatus(L"Output file not created");
                }
            }
            else {
                SetStatus(L"Failed (code " + std::to_wstring(result) + L")");
            }

            {
                std::lock_guard<std::mutex> lock(g_progressMutex);
                g_progress.isEncoding = false;
            }
            g_isTranscoding = false;
            if (g_windowAlive) PostMessage(hwnd, WM_USER + 1, 0, 0);
        });
        return 0;
    }

    case WM_USER + 1:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ScreenToClient(hwnd, &pt);

         
        if (PtInRect(&iconRect,pt)) return HTCLIENT;
        if (PtInRect(&buttonRect, pt)) return HTCLIENT;
        for (int i = 0; i < 4; i++) if (PtInRect(&g_encodingButtons[i].rect, pt)) return HTCLIENT;
        for (int i = 0; i < 4; i++) if (PtInRect(&g_formatButtons[i].rect, pt)) return HTCLIENT;
        RECT clientRect = { 0, 0, DESIGN_X, DESIGN_Y };
        if (PtInRect(&clientRect, pt)) return HTCAPTION;
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        HDC memDC = g_memDC ? g_memDC : CreateCompatibleDC(hdc);
        HBITMAP tempBitmap = nullptr;
        HBITMAP tempOldBitmap = nullptr;
        if (!g_memDC) {
            tempBitmap = CreateCompatibleBitmap(hdc, DESIGN_X, DESIGN_Y);
            tempOldBitmap = (HBITMAP)SelectObject(memDC, tempBitmap);
        }

        if (g_hBackgroundBitmap) {
            HDC bgDC = CreateCompatibleDC(memDC);
            HBITMAP old = (HBITMAP)SelectObject(bgDC, g_hBackgroundBitmap);
            int offset = 2;
            BitBlt(memDC, -offset, -offset, g_backgroundImg.width - offset, g_backgroundImg.height - offset, bgDC, 0, 0, SRCCOPY);
            SelectObject(bgDC, old);
            DeleteDC(bgDC);

            Graphics graphics(memDC);
            if (pImage) {
                graphics.DrawImage(pImage, int(buttonRect.left + ix1), int(buttonRect.top + iy1), pImage->GetWidth(), pImage->GetHeight());
            }

            std::wstring text = GetStatus();
            int glowR = min(222, 125 + glowIntensity * 2);
            int glowG = min(222, 100 + glowIntensity * 2);
            int glowB = min(222, 25 + glowIntensity * 2);

            HFONT hOldFont = g_fontStatus ? (HFONT)SelectObject(memDC, g_fontStatus) : nullptr;
            SetTextColor(memDC, RGB(glowR, glowG, glowB));
            SetBkMode(memDC, TRANSPARENT);
            RECT textRect = { 191, 314, 340, 513 };
            DrawTextW(memDC, text.c_str(), -1, &textRect, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
            if (hOldFont) SelectObject(memDC, hOldFont);

            for (int i = 0; i < 4; i++) {
                bool isSelected = (g_encodingButtons[i].option == g_selectedEncodingOption);
                DrawEncodingButton(memDC, g_encodingButtons[i], isSelected);
            }

            if (mled1 && mled2) {
                if (miniled == 0) {
                    graphics.DrawImage(mled1, (int)MLED1.left, (int)MLED1.top, mled1->GetWidth(), mled1->GetHeight());
                    graphics.DrawImage(mled2, (int)MLED2.left, (int)MLED2.top, mled2->GetWidth(), mled2->GetHeight());
                }
                else {
                    graphics.DrawImage(mled2, (int)MLED1.left, (int)MLED1.top, mled1->GetWidth(), mled1->GetHeight());
                    graphics.DrawImage(mled1, (int)MLED2.left, (int)MLED2.top, mled2->GetWidth(), mled2->GetHeight());
                }
            }

            if (led1 && led2) {
                if (statusled == 0) {
                    graphics.DrawImage(led1, (int)LED1.left, (int)LED1.top, led1->GetWidth(), led1->GetHeight());
                    graphics.DrawImage(led2, (int)LED2.left, (int)LED2.top, led2->GetWidth(), led2->GetHeight());
                }
                else {
                    graphics.DrawImage(led2, (int)LED1.left, (int)LED1.top, led1->GetWidth(), led1->GetHeight());
                    graphics.DrawImage(led1, (int)LED2.left, (int)LED2.top, led2->GetWidth(), led2->GetHeight());
                }
            }

            static float rotationAngle1 = 0.0f;
            static float rotationAngle2 = 0.0f;
            rotationAngle1 += 1.0f;
            rotationAngle2 += 2.0f;
            if (rotationAngle1 >= 360.0f) rotationAngle1 -= 360.0f;
            if (rotationAngle2 >= 360.0f) rotationAngle2 -= 360.0f;

            if (b1) DrawRotatedImage(graphics, b1, (float)ROAD1.left, (float)ROAD1.top, rotationAngle1);
            if (b2) DrawRotatedImage(graphics, b2, (float)ROAD2.left, (float)ROAD2.top, rotationAngle2);

            for (int i = 0; i < 4; i++) {
                bool isSelected = (g_formatButtons[i].format == g_selectedFormat);
                DrawFormatButton(memDC, g_formatButtons[i], isSelected);
            }

            if (g_progress.isEncoding) {
                DrawProgressMeter(memDC, 1, 570, 460, 70);
            }
        }

        DrawFloatingIcon(memDC);

        BitBlt(hdc, 0, 0, DESIGN_X, DESIGN_Y, memDC, 0, 0, SRCCOPY);
        if (!g_memDC) {
            SelectObject(memDC, tempOldBitmap);
            DeleteObject(tempBitmap);
            DeleteDC(memDC);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        mx = LOWORD(lParam);
        my = HIWORD(lParam);
        POINT pt = { mx, my };


        // Check if mouse is over icon
        mouseOverIcon = PtInRect(&iconRect, pt);
        if (mouseOverIcon) {
            SetCursor(LoadCursor(nullptr, IDC_HAND));
        }



        for (int i = 0; i < 4; i++) if (PtInRect(&g_encodingButtons[i].rect, pt)) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return 0; }
        for (int i = 0; i < 4; i++) if (PtInRect(&g_formatButtons[i].rect, pt)) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return 0; }

        SetCursor(LoadCursor(nullptr, IDC_ARROW));

        if (PtInRect(&buttonRect, pt)) {
            ix1 = (rand() % 2 == 0) ? 2 : -2;
            iy1 = (rand() % 2 == 0) ? 2 : -2;
            RECT butt = { buttonRect.left - 2, buttonRect.top - 2, buttonRect.right + 2, buttonRect.bottom + 2 };
            InvalidateRect(hwnd, &butt, TRUE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };


        if (PtInRect(&buttonRect, pt)) { DestroyWindow(hwnd); return 0; }





        // Check if clicked on floating icon
        if (PtInRect(&iconRect, pt) && iconVisible) {
            OpenURLFromIcon();
            iconVisible = false;
            // Invalidate the area where the icon was
            RECT updateRect = { iconX - 5, iconY - 5, iconX + 45, iconY + 45 };
            InvalidateRect(hwnd, &updateRect, TRUE);
            return 0;
        }



        for (int i = 0; i < 4; i++) {
            if (PtInRect(&g_formatButtons[i].rect, pt)) {
                g_selectedFormat = g_formatButtons[i].format;
                SetStatus(L"Output Format: " + std::wstring(g_formatButtons[i].label));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }

        for (int i = 0; i < 4; i++) {
            if (PtInRect(&g_encodingButtons[i].rect, pt)) {
                g_selectedEncodingOption = g_encodingButtons[i].option;
                SetStatus(L"Selected Quality: " + std::wstring(g_encodingButtons[i].label));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        return 0;
    }

    case WM_DESTROY:
        g_windowAlive = false;
        g_mainHwnd = nullptr;
        request_transcode_cancel();
        if (g_workerThread.joinable()) {
            g_workerThread.join();
        }
        KillTimer(hwnd, TIMER_ID);
        KillTimer(hwnd, TIMER_BOB);
        KillTimer(hwnd, TIMER_MINI);
        KillTimer(hwnd, TIMER_FLOAT);

        FreeImage(g_backgroundImg);
        if (g_hBackgroundBitmap) { DeleteObject(g_hBackgroundBitmap); g_hBackgroundBitmap = nullptr; }
        if (g_memDC) {
            SelectObject(g_memDC, g_oldMemBitmap);
            DeleteObject(g_memBitmap);
            DeleteDC(g_memDC);
            g_memDC = nullptr;
            g_memBitmap = nullptr;
        }
        auto delFont = [](HFONT& f) { if (f) { DeleteObject(f); f = nullptr; } };
        delFont(g_fontStatus);
        delFont(g_fontEncNormal);
        delFont(g_fontEncBold);
        delFont(g_fontFmtNormal);
        delFont(g_fontFmtBold);
        delFont(g_fontProgTitle);
        delFont(g_fontProgStats);

        delete pImage; pImage = nullptr;
        delete b1; b1 = nullptr;
        delete b2; b2 = nullptr;
        delete led1; led1 = nullptr;
        delete led2; led2 = nullptr;
        delete mled1; mled1 = nullptr;
        delete mled2; mled2 = nullptr;
        delete floatingIcon; floatingIcon = nullptr;
        GdiplusShutdown(gdiplusToken);

        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    WNDCLASSW wc{};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Cheetah";
    RegisterClassW(&wc);

    int posX = (GetSystemMetrics(SM_CXSCREEN) - DESIGN_X) / 2;
    int posY = (GetSystemMetrics(SM_CYSCREEN) - DESIGN_Y) / 2;

    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED, L"Cheetah", L"Cheetah", WS_POPUP,
        posX, posY, DESIGN_X, DESIGN_Y, nullptr, nullptr, hInstance, nullptr);

    if (!hwnd) return -1;

    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 0, LWA_COLORKEY);

    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
    SetWindowLongPtr(hwnd, GWL_STYLE, style);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}