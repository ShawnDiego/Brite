#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <initguid.h>
#include <sensorsapi.h>
#include <sensors.h>
#include <devpkey.h>
#include <setupapi.h>
#include <shlwapi.h>
#include <portabledevicetypes.h>
#include <wrl/client.h>
#include <thread>
#include <chrono>
#include <algorithm>
#include <vector>
#include <cwchar>
#include <atomic>
#include <mutex>
#include <gdiplus.h>

#include "hid.h"
#include "resource.h"
#include "Settings.h"
#include "OSDWindow.h"
#include "TrayPopup.h"
#include "Log.h"
#include "LogWindow.h"
#include "SettingsWindow.h"

#pragma comment(lib, "hid.lib")
#pragma comment(lib, "sensorsapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "gdiplus.lib")

using Microsoft::WRL::ComPtr;
using namespace Gdiplus;

/* ---------- globals ---------- */
static HINSTANCE  g_hInst              = nullptr;
HWND              g_hMain              = nullptr;
constexpr UINT    WMAPP_NOTIFYCALLBACK = WM_APP + 1;
constexpr wchar_t kWndClass[]          = L"StudioBrightnessClass";

constexpr wchar_t kReleaseUrl[] = L"https://github.com/LitteRabbit-37/Studio-Brightness-PlusPlus/releases";
extern const wchar_t kAppVersion[] = L"2.1.2";

/* ---------- system tray icon GUID ---------- */
DEFINE_GUID(GUID_PrinterIcon, 0x9d0b8b92, 0x4e1c, 0x488e, 0xa1, 0xe1, 0x23, 0x31, 0xaf, 0xce, 0x2c, 0xb5);

/* ---------- multi-display state ---------- */
std::vector<DisplayDevice> g_displays;
std::mutex                 g_displayMutex;

// GDI+
static ULONG_PTR gdiplusToken;

enum class OSDPolicy {
	RespectSetting,
	ForceShow,
	Hide
};

static bool shouldShowOSD(OSDPolicy policy) {
	switch (policy) {
	case OSDPolicy::ForceShow:
		return true;
	case OSDPolicy::RespectSetting:
		return g_settings.showOSD;
	case OSDPolicy::Hide:
	default:
		return false;
	}
}

// Auto-adjust control
static long computeDeadband(ULONG minB, ULONG maxB) {
	long range = (long)std::max<ULONG>(1, maxB - minB);
	long byPct = std::max(1L, (long)(range * 0.03f));
	return std::max(byPct, 1500L);
}

static void unregisterHotkeys(HWND h) {
	UnregisterHotKey(h, ID_HOTKEY_UP);
	UnregisterHotKey(h, ID_HOTKEY_DOWN);
	UnregisterHotKey(h, ID_HOTKEY_CUSTOM_UP);
	UnregisterHotKey(h, ID_HOTKEY_CUSTOM_DOWN);
}

static bool registerOneHotkey(HWND h, int id, UINT mods, UINT vk, const wchar_t *label, bool required) {
	if (RegisterHotKey(h, id, mods, vk))
		return true;

	DWORD err = GetLastError();
	Log::Warn(L"Failed to register hotkey %s (mods=0x%X, vk=0x%X, err=%lu)", label, mods, vk, err);
	return !required;
}

bool registerHotkeys(HWND h) {
	unregisterHotkeys(h);

	// Always register F1/F2 as fixed global brightness hotkeys.
	bool defaultsOk = true;
	defaultsOk = registerOneHotkey(h, ID_HOTKEY_DOWN, 0, VK_F1, L"Default F1 (decrease)", true) && defaultsOk;
	defaultsOk = registerOneHotkey(h, ID_HOTKEY_UP, 0, VK_F2, L"Default F2 (increase)", true) && defaultsOk;

	// Register optional custom hotkeys as extras, without replacing F1/F2.
	if (g_settings.enableCustomHotkeys) {
		if (g_settings.hkUp.vk)
			registerOneHotkey(h, ID_HOTKEY_CUSTOM_UP, g_settings.hkUp.mods, g_settings.hkUp.vk,
			                  L"Custom increase", false);
		if (g_settings.hkDown.vk)
			registerOneHotkey(h, ID_HOTKEY_CUSTOM_DOWN, g_settings.hkDown.mods, g_settings.hkDown.vk,
			                  L"Custom decrease", false);
	}
	return defaultsOk;
}

/* ---------- prototypes ---------- */
/* ---------- systray helpers ---------- */
BOOL AddNotificationIcon(HWND h) {
	NOTIFYICONDATA nid{sizeof(nid)};
	nid.hWnd             = h;
	nid.uID              = 1;
	nid.uFlags           = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_GUID;
	nid.guidItem         = GUID_PrinterIcon;
	nid.uCallbackMessage = WMAPP_NOTIFYCALLBACK;
	nid.hIcon            = LoadIcon(g_hInst, MAKEINTRESOURCE(IDI_MYICON));
	wcscpy_s(nid.szTip, L"Studio Brightness ++");
	Shell_NotifyIcon(NIM_ADD, &nid);
	nid.uVersion = NOTIFYICON_VERSION_4;
	return Shell_NotifyIcon(NIM_SETVERSION, &nid);
}
BOOL DeleteNotificationIcon() {
	NOTIFYICONDATA nid{sizeof(nid)};
	nid.uFlags   = NIF_GUID;
	nid.guidItem = GUID_PrinterIcon;
	return Shell_NotifyIcon(NIM_DELETE, &nid);
}

/* ---------- ALS via ISensorEvents ---------- */
class AlsSensorListener : public ISensorEvents {
public:
	AlsSensorListener() : refCount_(1) {}

	// IUnknown
	STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override {
		if (riid == IID_IUnknown || riid == __uuidof(ISensorEvents)) {
			*ppv = static_cast<ISensorEvents *>(this);
			AddRef();
			return S_OK;
		}
		*ppv = nullptr;
		return E_NOINTERFACE;
	}
	STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refCount_); }
	STDMETHODIMP_(ULONG) Release() override {
		ULONG c = InterlockedDecrement(&refCount_);
		if (c == 0) delete this;
		return c;
	}

	// ISensorEvents
	STDMETHODIMP OnStateChanged(ISensor *, SensorState) override { return S_OK; }
	STDMETHODIMP OnDataUpdated(ISensor *, ISensorDataReport *pReport) override {
		if (!pReport) return S_OK;
		PROPVARIANT v;
		PropVariantInit(&v);
		if (SUCCEEDED(pReport->GetSensorValue(SENSOR_DATA_TYPE_LIGHT_LEVEL_LUX, &v))) {
			float lux = 100.f;
			if (v.vt == VT_R4)
				lux = v.fltVal;
			else if (v.vt == VT_R8)
				lux = static_cast<float>(v.dblVal);
			lastLux_.store(lux, std::memory_order_relaxed);
			alive_.store(true, std::memory_order_relaxed);
		}
		PropVariantClear(&v);
		return S_OK;
	}
	STDMETHODIMP OnEvent(ISensor *, REFGUID, IPortableDeviceValues *) override { return S_OK; }
	STDMETHODIMP OnLeave(REFSENSOR_ID) override { return S_OK; }

	float    lux()     const { return lastLux_.load(std::memory_order_relaxed); }
	bool     alive()   const { return alive_.load(std::memory_order_relaxed); }

	GUID     containerId = {};
	ComPtr<ISensor> sensor;

private:
	LONG              refCount_;
	std::atomic<float> lastLux_{100.f};
	std::atomic<bool>  alive_{false};
};

static std::vector<AlsSensorListener *> g_alsListeners;
static std::mutex                       g_alsMutex;

// Extract ContainerId from a sensor device path by looking up its parent chain.
// The sensor path typically contains the HID instance ID which shares a ContainerId
// with the display's USB composite device.
static GUID getContainerIdFromDevicePath(const std::wstring &devPath) {
	GUID cid = {};

	if (!StrStrIW(devPath.c_str(), L"VID_05AC"))
		return cid;

	// Sensor device path: \\?\HID#VID_05AC&PID_xxxx&MI_08#inst#{guid}\{sub}
	// Instance ID:         HID\VID_05AC&PID_xxxx&MI_08\inst
	// Match by converting instId separators (\->#) and checking if it appears in devPath.
	static const GUID GUID_DEVCLASS_SENSOR = {0x5175D334, 0xC371, 0x4806,
	                                           {0xB3, 0xBA, 0x71, 0xFD, 0x53, 0xC9, 0x25, 0x8D}};

	HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVCLASS_SENSOR, nullptr, 0, DIGCF_PRESENT);
	if (set == INVALID_HANDLE_VALUE) return cid;

	SP_DEVINFO_DATA devInfo{sizeof(devInfo)};
	for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &devInfo); ++i) {
		wchar_t instId[512] = {};
		if (!SetupDiGetDeviceInstanceIdW(set, &devInfo, instId, 512, nullptr))
			continue;

		// Convert backslashes to # to match device path format
		std::wstring normalized = instId;
		for (auto &ch : normalized)
			if (ch == L'\\') ch = L'#';

		// Check if this instance ID matches the sensor device path
		if (!StrStrIW(devPath.c_str(), normalized.c_str()))
			continue;

		DWORD type = 0, size = 0;
		SetupDiGetDevicePropertyW(set, &devInfo, &DEVPKEY_Device_ContainerId,
		                          &type, nullptr, 0, &size, 0);
		if (size == sizeof(GUID)) {
			SetupDiGetDevicePropertyW(set, &devInfo, &DEVPKEY_Device_ContainerId,
			                          &type, (PBYTE)&cid, sizeof(GUID), nullptr, 0);
			break;
		}
	}

	SetupDiDestroyDeviceInfoList(set);
	return cid;
}

static void initAlsSensors() {
	ComPtr<ISensorManager> mgr;
	if (FAILED(CoCreateInstance(CLSID_SensorManager, nullptr, CLSCTX_INPROC_SERVER,
	                            IID_PPV_ARGS(&mgr)))) {
		Log::Warn(L"ALS: Failed to create SensorManager");
		return;
	}

	ComPtr<ISensorCollection> col;
	if (FAILED(mgr->GetSensorsByType(SENSOR_TYPE_AMBIENT_LIGHT, &col))) {
		Log::Info(L"ALS: No ambient light sensors found");
		return;
	}

	ULONG count = 0;
	col->GetCount(&count);
	Log::Info(L"ALS: Found %lu ambient light sensor(s)", count);

	std::lock_guard<std::mutex> lock(g_alsMutex);

	for (ULONG i = 0; i < count; ++i) {
		ComPtr<ISensor> sensor;
		if (FAILED(col->GetAt(i, &sensor)))
			continue;

		// Get sensor ID for logging
		SENSOR_ID sid = {};
		sensor->GetID(&sid);

		// Get device path for ContainerId correlation
		PROPVARIANT pvPath;
		PropVariantInit(&pvPath);

		std::wstring sensorInfo = L"(unknown)";
		if (SUCCEEDED(sensor->GetProperty(SENSOR_PROPERTY_FRIENDLY_NAME, &pvPath))) {
			if (pvPath.vt == VT_LPWSTR && pvPath.pwszVal)
				sensorInfo = pvPath.pwszVal;
		}
		PropVariantClear(&pvPath);

		// Try to get device path for ContainerId matching
		GUID cid = {};
		PropVariantInit(&pvPath);
		if (SUCCEEDED(sensor->GetProperty(SENSOR_PROPERTY_DEVICE_PATH, &pvPath))) {
			if (pvPath.vt == VT_LPWSTR && pvPath.pwszVal) {
				std::wstring devPath = pvPath.pwszVal;
				cid = getContainerIdFromDevicePath(devPath);
				Log::Info(L"ALS: Sensor %lu device path: %s", i, devPath.c_str());
			}
		}
		PropVariantClear(&pvPath);

		auto *listener       = new AlsSensorListener();
		listener->sensor     = sensor;
		listener->containerId = cid;

		HRESULT hr = sensor->SetEventSink(listener);
		if (SUCCEEDED(hr)) {
			// Request ~500ms update interval
			ComPtr<IPortableDeviceValues> params;
			if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceValues, nullptr,
			                               CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&params)))) {
				params->SetUnsignedIntegerValue(SENSOR_PROPERTY_CURRENT_REPORT_INTERVAL, 500);
				sensor->SetProperties(params.Get(), nullptr);
			}
			Log::Info(L"ALS: Registered listener for sensor %lu: %s", i, sensorInfo.c_str());
			g_alsListeners.push_back(listener);
		} else {
			Log::Warn(L"ALS: SetEventSink failed for sensor %lu (0x%08X)", i, hr);
			listener->Release();
		}
	}
}

static void cleanupAlsSensors() {
	std::lock_guard<std::mutex> lock(g_alsMutex);
	for (auto *l : g_alsListeners) {
		if (l->sensor)
			l->sensor->SetEventSink(nullptr);
		l->Release();
	}
	g_alsListeners.clear();
}

// Get lux from the best available sensor for a given display.
// If the display has an ALS (matched by ContainerId), use it.
// Otherwise use the master sensor (index 0 or user-selected).
static float getAmbientLux(const DisplayDevice &dev) {
	std::lock_guard<std::mutex> lock(g_alsMutex);
	if (g_alsListeners.empty())
		return 100.f;

	// Try to find a sensor matching this display's ContainerId
	GUID zero = {};
	if (memcmp(&dev.containerId, &zero, sizeof(GUID)) != 0) {
		for (auto *l : g_alsListeners) {
			if (memcmp(&l->containerId, &dev.containerId, sizeof(GUID)) == 0 && l->alive())
				return l->lux();
		}
	}

	// Fallback: use first alive sensor (master)
	for (auto *l : g_alsListeners) {
		if (l->alive())
			return l->lux();
	}

	return 100.f;
}

/* ---------- mapping lux to brightness ---------- */
static ULONG mapLuxToBrightness(float lux, const DisplayDevice &dev) {
	float scale = std::clamp(lux, 2.f, 5000.f) / dev.baseLux;
	float tgt   = dev.baseBrightness * scale;
	return static_cast<ULONG>(std::clamp(tgt, (float)dev.minBrightness, (float)dev.maxBrightness));
}

/* ---------- Central Brightness Setter ---------- */
static void SetBrightness(DisplayDevice &dev, ULONG val, bool isUserAction, OSDPolicy osdPolicy) {
	ULONG safeVal = std::clamp(val, dev.minBrightness, dev.maxBrightness);
	if (safeVal != dev.currentBrightness) {
		int rc = dev.setBrightness(safeVal);
		if (rc != 0) {
			Log::Warn(L"setBrightness failed on %s (rc=%d)", dev.name.c_str(), rc);
			return;
		}
		dev.currentBrightness = safeVal;

		if (isUserAction) {
			dev.baseBrightness = safeVal;
			if (safeVal != dev.minBrightness && safeVal != dev.maxBrightness)
				dev.baseLux = getAmbientLux(dev);
		}

		if (shouldShowOSD(osdPolicy))
			OSDWindow::Show((int)dev.currentBrightness, (int)dev.maxBrightness);
	}
}

// Map a brightness value from one display's range to another using nit calibration.
// This ensures perceived brightness matches across displays with different nit ceilings.
static ULONG mapBrightnessAcrossDisplays(ULONG val, const DisplayDevice &from, const DisplayDevice &to) {
	if (from.maxNits == to.maxNits && from.maxBrightness == to.maxBrightness && from.minBrightness == to.minBrightness)
		return val;
	float fromRange = (float)(from.maxBrightness - from.minBrightness);
	if (fromRange <= 0.f) return val;
	float pct  = (float)(val - from.minBrightness) / fromRange;
	float nits = pct * from.maxNits;
	float toPct = std::clamp(nits / to.maxNits, 0.f, 1.f);
	return to.minBrightness + (ULONG)(toPct * (float)(to.maxBrightness - to.minBrightness));
}

// Apply brightness to all connected displays (linked mode, proportional nit mapping)
static void SetBrightnessLinked(ULONG val, const DisplayDevice &refDev, bool isUserAction, OSDPolicy osdPolicy) {
	for (auto &dev : g_displays) {
		ULONG mapped = mapBrightnessAcrossDisplays(val, refDev, dev);
		SetBrightness(dev, mapped, isUserAction, osdPolicy);
	}
}

// Apply brightness change based on current mode (linked or single display)
static void ApplyBrightness(ULONG val, bool isUserAction, OSDPolicy osdPolicy) {
	std::lock_guard<std::mutex> lock(g_displayMutex);
	if (g_displays.empty()) return;

	if (g_settings.linkedMode || g_displays.size() == 1) {
		ULONG idx = std::min((ULONG)(g_displays.size() - 1), g_settings.activeDisplayIndex);
		SetBrightnessLinked(val, g_displays[idx], isUserAction, osdPolicy);
	} else {
		ULONG idx = std::min((ULONG)(g_displays.size() - 1), g_settings.activeDisplayIndex);
		SetBrightness(g_displays[idx], val, isUserAction, osdPolicy);
	}
}

/* ---------- helpers: brightness step ---------- */
static void adjustBrightnessByStep(int direction, OSDPolicy osdPolicy) {
	std::lock_guard<std::mutex> lock(g_displayMutex);
	if (g_displays.empty()) return;

	ULONG idx = std::min((ULONG)(g_displays.size() - 1), g_settings.activeDisplayIndex);
	auto &ref = g_displays[idx];
	ULONG step = (ref.maxBrightness - ref.minBrightness) / g_settings.brightnessSteps;
	if (step < 1) step = 1;

	ULONG newBrightness = ref.currentBrightness;
	if (direction > 0) {
		if (ref.currentBrightness < ref.maxBrightness) {
			ULONG actualStep = std::min(step, ref.maxBrightness - ref.currentBrightness);
			newBrightness    = ref.currentBrightness + actualStep;
		}
	} else if (direction < 0) {
		if (ref.currentBrightness > ref.minBrightness) {
			ULONG actualStep = std::min(step, ref.currentBrightness - ref.minBrightness);
			newBrightness    = ref.currentBrightness - actualStep;
		}
	}

	if (newBrightness != ref.currentBrightness) {
		if (g_settings.linkedMode || g_displays.size() == 1) {
			SetBrightnessLinked(newBrightness, ref, true, osdPolicy);
		} else {
			SetBrightness(ref, newBrightness, true, osdPolicy);
		}
	}
}

static void adjustBrightnessFromKeyboard(int direction) {
	adjustBrightnessByStep(direction, OSDPolicy::ForceShow);
}

/* ---------- Options Dialog (removed - now uses SettingsWindow) ---------- */

/* ---------- helpers for tray menu display list ---------- */
static std::wstring buildDisplayStatusLine() {
	std::lock_guard<std::mutex> lock(g_displayMutex);
	if (g_displays.empty())
		return L"\U0001F534 No Display Detected";

	if (g_displays.size() == 1)
		return std::wstring(L"\U0001F7E2 ") + g_displays[0].name + L" Connected";

	// Multiple displays
	std::wstring line = L"\U0001F7E2 ";
	line += std::to_wstring(g_displays.size());
	line += L" Displays Connected";
	return line;
}

/* ---------- hidden window & WndProc ---------- */
LRESULT CALLBACK HiddenWndProc(HWND h, UINT m, WPARAM wParam, LPARAM lParam) {
	if (m == WM_HOTKEY) {
		if (wParam == ID_HOTKEY_UP || wParam == ID_HOTKEY_CUSTOM_UP) {
			adjustBrightnessFromKeyboard(+1);
			return 0;
		}
		if (wParam == ID_HOTKEY_DOWN || wParam == ID_HOTKEY_CUSTOM_DOWN) {
			adjustBrightnessFromKeyboard(-1);
			return 0;
		}
	}
	if (m == WM_INPUT) {
		UINT dwSize = 0;
		GetRawInputData((HRAWINPUT)lParam, RID_INPUT, nullptr, &dwSize, sizeof(RAWINPUTHEADER));
		if (dwSize) {
			std::vector<BYTE> lpb(dwSize);
			if (GetRawInputData((HRAWINPUT)lParam, RID_INPUT, lpb.data(), &dwSize, sizeof(RAWINPUTHEADER)) == dwSize) {
				RAWINPUT *raw = (RAWINPUT *)lpb.data();
				if (raw->header.dwType == RIM_TYPEHID) {
					const RAWHID &hid = raw->data.hid;
					for (ULONG i = 0; i < hid.dwCount; ++i) {
						const BYTE *report = hid.bRawData + i * hid.dwSizeHid;
						if (hid.dwSizeHid >= 3) {
							USHORT usage = report[1] | (report[2] << 8);
							if (usage == 0x006F)
								adjustBrightnessFromKeyboard(+1);
							else if (usage == 0x0070)
								adjustBrightnessFromKeyboard(-1);
						}
					}
				}
			}
		}
		return 0;
	}
	if (m == WMAPP_NOTIFYCALLBACK) {
		if (LOWORD(lParam) == WM_LBUTTONUP) {
			int   pct    = 50;
			ULONG refMin = 1000;
			ULONG refMax = 60000;
			{
				std::lock_guard<std::mutex> lock(g_displayMutex);
				if (g_displays.empty()) return 0;
				ULONG idx = std::min((ULONG)(g_displays.size() - 1), g_settings.activeDisplayIndex);
				auto &ref = g_displays[idx];
				int range = ref.maxBrightness - ref.minBrightness;
				if (range <= 0) range = 1;
				pct    = (int)((float)(ref.currentBrightness - ref.minBrightness) / (float)range * 100.0f);
				refMin = ref.minBrightness;
				refMax = ref.maxBrightness;
			}

			TrayPopup::Show(h, pct, [refMin, refMax](int newPct) {
				ULONG r   = refMax - refMin;
				ULONG val = refMin + (ULONG)((float)r * (float)newPct / 100.0f);
				ApplyBrightness(val, true, OSDPolicy::Hide);
			});
			return 0;
		}

		if (LOWORD(lParam) == WM_RBUTTONUP) {
			HMENU hMenu = CreatePopupMenu();

			std::wstring statusLine = buildDisplayStatusLine();
			AppendMenuW(hMenu, MF_STRING | MF_DISABLED, 0, statusLine.c_str());

			// Display list with selection (only when multiple)
			{
				std::lock_guard<std::mutex> lock(g_displayMutex);
				if (g_displays.size() > 1) {
					ULONG activeIdx = std::min((ULONG)(g_displays.size() - 1), g_settings.activeDisplayIndex);
					for (size_t i = 0; i < g_displays.size(); ++i) {
						std::wstring item = L"    \U0001F7E2 " + g_displays[i].name;
						UINT flags = MF_STRING;
						if (g_settings.linkedMode) {
							flags |= MF_CHECKED | MF_GRAYED;
						} else {
							flags |= (i == activeIdx) ? MF_CHECKED : MF_UNCHECKED;
						}
						AppendMenuW(hMenu, flags, IDM_SELECT_DISPLAY + i, item.c_str());
					}
					AppendMenuW(hMenu, MF_STRING | (g_settings.linkedMode ? MF_CHECKED : 0),
					            IDM_LINKED_MODE, L"Linked Displays");
				}
			}

			AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
			AppendMenuW(hMenu, MF_STRING | (g_settings.autoAdjustEnabled.load() ? MF_CHECKED : 0), IDM_TOGGLE_AUTO,
			            L"Automatic Brightness");
			AppendMenuW(hMenu, MF_STRING, IDM_OPTIONS, L"Options...");
			AppendMenuW(hMenu, MF_STRING, IDM_SHOW_LOGS, L"Logs...");
			AppendMenuW(hMenu, MF_STRING, IDM_CHECK_UPDATE, L"Check update");
			wchar_t versionLabel[32];
			swprintf_s(versionLabel, L"Version %s", kAppVersion);
			AppendMenuW(hMenu, MF_STRING | MF_DISABLED | MF_GRAYED, IDM_VERSION_INFO, versionLabel);
			AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
			AppendMenuW(hMenu, MF_STRING, IDM_EXIT, L"Quit");

			POINT pt;
			GetCursorPos(&pt);
			SetForegroundWindow(h);
			int cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, h, nullptr);
			DestroyMenu(hMenu);

			if (cmd == IDM_TOGGLE_AUTO) {
				g_settings.autoAdjustEnabled.store(!g_settings.autoAdjustEnabled.load());
				g_settings.Save();
			} else if (cmd == IDM_LINKED_MODE) {
				g_settings.linkedMode = !g_settings.linkedMode;
				g_settings.Save();
			} else if (cmd >= IDM_SELECT_DISPLAY && cmd < IDM_SELECT_DISPLAY + 16) {
				g_settings.activeDisplayIndex = (ULONG)(cmd - IDM_SELECT_DISPLAY);
				g_settings.Save();
			} else if (cmd == IDM_OPTIONS) {
				SettingsWindow::Show();
			} else if (cmd == IDM_SHOW_LOGS) {
				LogWindow::Show();
			} else if (cmd == IDM_CHECK_UPDATE) {
				auto r = ShellExecuteW(h, L"open", kReleaseUrl, nullptr, nullptr, SW_SHOWNORMAL);
				if ((UINT_PTR)r <= 32)
					MessageBoxW(h, L"Unable to open releases page.", L"StudioBrightnessPlusPlus", MB_ICONERROR);
			} else if (cmd == IDM_EXIT) {
				PostMessage(h, WM_CLOSE, 0, 0);
			}
			return 0;
		}
	}
	if (m == WM_DESTROY) {
		cleanupAlsSensors();
		{
			std::lock_guard<std::mutex> lock(g_displayMutex);
			g_displays.clear(); // destructors close handles
		}
		DeleteNotificationIcon();
		unregisterHotkeys(h);
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProc(h, m, wParam, lParam);
}

bool RegisterHiddenClass() {
	WNDCLASSEXW wc{sizeof(wc)};
	wc.lpfnWndProc   = HiddenWndProc;
	wc.hInstance     = g_hInst;
	wc.hIcon         = LoadIcon(g_hInst, MAKEINTRESOURCE(IDI_MYICON));
	wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
	wc.lpszClassName = kWndClass;
	ATOM a = RegisterClassExW(&wc);
	if (!a) {
		wchar_t buf[128];
		wsprintf(buf, L"RegisterClassExW failed (%lu)", GetLastError());
		MessageBoxW(nullptr, buf, L"StudioBrightnessPlusPlus", MB_ICONERROR | MB_TOPMOST);
		return false;
	}
	return true;
}

/* ---------- background worker thread ---------- */
void startWorker() {
	std::thread([] {
		CoInitializeEx(nullptr, COINIT_MULTITHREADED);

		// Initialize ALS sensors
		initAlsSensors();

		DWORD lastEnumerateTick = 0;
		constexpr DWORD kEnumerateCooldownMs = 3000; // re-scan every 3s at most

		for (;;) {
			/* ---------- device (re)connection attempt ---------- */
			{
				std::lock_guard<std::mutex> lock(g_displayMutex);

				// Check existing devices are still alive
				bool anyDead = false;
				for (auto &dev : g_displays) {
					ULONG tmp;
					if (dev.getBrightness(&tmp) != 0) {
						Log::Warn(L"Device %s disconnected", dev.name.c_str());
						dev.close();
						anyDead = true;
					}
				}

				// Remove dead devices
				if (anyDead) {
					g_displays.erase(
					    std::remove_if(g_displays.begin(), g_displays.end(),
					                   [](const DisplayDevice &d) { return !d.isOpen(); }),
					    g_displays.end());
				}

				// Re-scan for new devices only when needed (empty or device lost)
				DWORD now = GetTickCount();
				bool needScan = g_displays.empty() || anyDead;
				if (needScan && now - lastEnumerateTick >= kEnumerateCooldownMs) {
					lastEnumerateTick = now;

					auto found = hid_enumerate();
					for (auto &newDev : found) {
						bool exists = false;
						for (const auto &existing : g_displays) {
							if (existing.devicePath == newDev.devicePath) {
								exists = true;
								break;
							}
						}
						if (exists) {
							newDev.close();
							continue;
						}

						// Initialize new device
						newDev.getBrightnessRange(&newDev.minBrightness, &newDev.maxBrightness);
						if (newDev.getBrightness(&newDev.currentBrightness) == 0) {
							newDev.baseBrightness = newDev.currentBrightness;
							newDev.baseLux = getAmbientLux(newDev);
						}
						Log::Info(L"Device %s ready [range %lu-%lu, current %lu]",
						          newDev.name.c_str(), newDev.minBrightness, newDev.maxBrightness,
						          newDev.currentBrightness);
						g_displays.push_back(std::move(newDev));
					}
				}
			}

			/* ---------- auto-brightness (linked mode) ---------- */
			if (g_settings.autoAdjustEnabled.load()) {
				std::lock_guard<std::mutex> lock(g_displayMutex);
				if (!g_displays.empty()) {
					// Use first display's sensor for master lux
					float lux = getAmbientLux(g_displays[0]);

					for (auto &dev : g_displays) {
						ULONG tgt  = mapLuxToBrightness(lux, dev);
						long  diff = (long)tgt - (long)dev.currentBrightness;
						long  db   = computeDeadband(dev.minBrightness, dev.maxBrightness);

						if (diff > db)
							diff -= db;
						else if (diff < -db)
							diff += db;
						else
							diff = 0;

						if (diff) {
							long step  = std::max((long)((dev.maxBrightness - dev.minBrightness) * 0.02f), 500L);
							long delta = std::clamp(diff, -step, step);
							SetBrightness(dev, dev.currentBrightness + delta, false, OSDPolicy::Hide);
						}
					}
				}
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
	}).detach();
}

/* ---------- WinMain ---------- */
int APIENTRY wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
	int argc = 0;
	LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	bool runAutoSleepTask = false;
	if (argv) {
		for (int i = 1; i < argc; ++i) {
			if (_wcsicmp(argv[i], L"--run-auto-sleep") == 0) {
				runAutoSleepTask = true;
				break;
			}
		}
		LocalFree(argv);
	}

	if (runAutoSleepTask) {
		INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_DATE_CLASSES};
		InitCommonControlsEx(&icc);
		CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
		g_settings.Load();
		int rc = RunScheduledSleepFlow();
		CoUninitialize();
		return rc;
	}

	HANDLE hSingleInstance = CreateMutexW(nullptr, TRUE, L"brt");
	if (GetLastError() == ERROR_ALREADY_EXISTS) {
		if (hSingleInstance) CloseHandle(hSingleInstance);
		return 0;
	}

	GdiplusStartupInput gdiplusStartupInput;
	GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
	g_hInst = hInst;
	INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_DATE_CLASSES};
	InitCommonControlsEx(&icc);

	g_settings.Load();
	bool realStartup = g_settings.IsStartupEnabled();
	if (g_settings.runAtStartup != realStartup) {
		if (g_settings.runAtStartup) g_settings.SetStartup(true);
	}

	Log::Info(L"Studio Brightness++ v%s starting", kAppVersion);

	if (!RegisterHiddenClass()) {
		CloseHandle(hSingleInstance);
		return 1;
	}

	SetLastError(0);
	HWND h  = CreateWindowW(kWndClass, L"", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
	                        400, 200, nullptr, nullptr, hInst, nullptr);
	g_hMain = h;
	if (!h) {
		wchar_t buf[128];
		wsprintf(buf, L"CreateWindowW failed (%lu)", GetLastError());
		MessageBoxW(nullptr, buf, L"StudioBrightnessPlusPlus", MB_ICONERROR | MB_TOPMOST);
		CloseHandle(hSingleInstance);
		return 1;
	}
	ShowWindow(h, SW_HIDE);

	RAWINPUTDEVICE rid;
	rid.usUsagePage = 0x0C;
	rid.usUsage     = 0x01;
	rid.dwFlags     = RIDEV_INPUTSINK;
	rid.hwndTarget  = h;
	if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
		MessageBoxW(nullptr, L"RegisterRawInputDevices failed", L"StudioBrightnessPlusPlus", MB_ICONERROR);
		CloseHandle(hSingleInstance);
		return 1;
	}

	if (!AddNotificationIcon(h)) {
		MessageBoxW(nullptr,
		            L"Failed to create the system tray icon.\nUse Task Manager to exit if needed.",
		            L"Studio Brightness ++", MB_ICONWARNING);
	}
	if (!registerHotkeys(h)) {
		Log::Warn(L"Default F1/F2 hotkeys were not fully registered; brightness key feedback may be unavailable.");
	}
	startWorker();

	MSG msg;
	while (GetMessage(&msg, nullptr, 0, 0)) {
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}

	GdiplusShutdown(gdiplusToken);
	CoUninitialize();
	CloseHandle(hSingleInstance);
	return 0;
}
