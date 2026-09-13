#include "ShopBuyback.h"
#include "Memory.h"
#include "stdafx.h"
#include "wvs/packet.h"
#include "wvs/util.h"

namespace ShopBuyback {
namespace {
constexpr DWORD kAddrSetShopDlg = 0x007529AD;
constexpr DWORD kAddrOnEvent = 0x00754110;
constexpr DWORD kAddrDrawList = 0x0075577A;
constexpr DWORD kAddrOnChildNotify = 0x00754005;
constexpr DWORD kAddrSendClose = 0x00753248;
constexpr DWORD kAddrCWndDestroy = 0x009E00AF;
constexpr DWORD kAddrOpenDlg = 0x00BE7910;
constexpr DWORD kAddrClientSocket = 0x00BE7914;
constexpr DWORD kAddrSendPacket = 0x0049637B;
constexpr DWORD kVtblShopDlgPrimary = 0x00AFE110;

constexpr int kOffTabSelected = 0x3C;
constexpr int kOffTabCount = 0x48;
constexpr int kOffTabWidthTotal = 0x1C;
constexpr int kOffTabInUse = 0x34;
constexpr int kOffTabFixedWidth = 0x38;
constexpr int kOffTabCtrl = 0x9C;
constexpr int kOffMustArray = 0xC8;
constexpr int kOffSellStrip = 0xA4;
constexpr int kNativeTabWidth = 0x32;

constexpr int kCtrlIdBuyTab = 0x3EA;
constexpr int kNotifyTabClick = 0x1F4;
constexpr int kTabIndexShop = 0;
constexpr int kTabIndexMust = 1;
constexpr int kTabDataMust = 1;
constexpr int kMsgLButtonDown = 0x201;

constexpr DWORD kAddrSetSelected = 0x004DE4A1;
constexpr DWORD kAddrAddTab = 0x004DE0E2;
constexpr DWORD kAddrCtrlTabDraw = 0x004DD903;

constexpr int kBarX0 = 5;
constexpr int kBarX1 = 227;
constexpr int kTabWidth = 56;
constexpr int kTabY = 95;
constexpr int kTabHeight = 21;
constexpr int kTabX = kBarX1 - 1 - kTabWidth;
constexpr int kCapWidth = 6;
constexpr int kLabelWidth = 45;
constexpr int kLabelHeight = 15;
constexpr int kLabelOffsetX = 11;
constexpr int kLabelOffsetY = 2;
constexpr int kLabelX = kTabX + (kTabWidth - kLabelWidth) / 2 + kLabelOffsetX;
constexpr int kLabelY = kTabY + (kTabHeight - kLabelHeight) / 2 + kLabelOffsetY;
constexpr int kNativeMaxWidth = kTabX - kBarX0 - 4;
constexpr int kHitX0 = kTabX - 4;
constexpr int kHitX1 = kTabX + kTabWidth + 4;
constexpr int kHitY0 = kTabY - 3;
constexpr int kHitY1 = kTabY + kTabHeight + 2;

constexpr unsigned short kOpcodeShopAction = 0x3D;
constexpr unsigned char kModeShowBuyback = 4;
constexpr unsigned char kModeShowShop = 5;

bool g_buybackMode = false;
bool g_hasSoldItems = false;
bool g_replacingShop = false;
bool g_shopHadMust = false;
bool g_tabAdded = false;
void *g_strip = nullptr;
int g_pendingSelect = -1;
int g_savedInventoryTab = -1;
int g_loadTries = 0;

IWzCanvasPtr g_labelSelected;
IWzCanvasPtr g_labelUnselected;
IWzCanvasPtr g_left[2];
IWzCanvasPtr g_fill[2];
IWzCanvasPtr g_right[2];
IWzCanvas *g_mustSelected = nullptr;
IWzCanvas *g_mustUnselected = nullptr;

IWzCanvasPtr LoadCanvas(const wchar_t *path) {
  IWzCanvasPtr canvas;
  IWzResManPtr &resMan = get_rm();
  if (!resMan)
    return canvas;

  VARIANT emptyPath;
  VARIANT emptyArchive;
  VARIANT result;
  VariantInit(&emptyPath);
  VariantInit(&emptyArchive);
  VariantInit(&result);
  _bstr_t uol(path);
  HRESULT hr = resMan->raw_GetObject(uol, emptyPath, emptyArchive, &result);
  VariantClear(&emptyPath);
  VariantClear(&emptyArchive);
  if (SUCCEEDED(hr)) {
    IUnknown *unknown = result.vt == VT_UNKNOWN    ? result.punkVal
                        : result.vt == VT_DISPATCH ? result.pdispVal
                                                   : nullptr;
    if (unknown) {
      IWzCanvas *raw = nullptr;
      if (SUCCEEDED(unknown->QueryInterface(__uuidof(IWzCanvas),
                                            reinterpret_cast<void **>(&raw)))) {
        canvas.Attach(raw);
      }
    }
  }
  VariantClear(&result);
  return canvas;
}

void EnsureTabSprites() {
  if (g_labelSelected && g_labelUnselected && g_left[0] && g_left[1])
    return;
  if (++g_loadTries > 30)
    return;
  if (!g_labelSelected)
    g_labelSelected = LoadCanvas(L"UI/UIWindow.img/Shop/TabBuy/enabled/4");
  if (!g_labelUnselected)
    g_labelUnselected = LoadCanvas(L"UI/UIWindow.img/Shop/TabBuy/disabled/4");
  if (!g_left[0])
    g_left[0] = LoadCanvas(L"UI/Basic.img/Tab3/left0");
  if (!g_left[1])
    g_left[1] = LoadCanvas(L"UI/Basic.img/Tab3/left1");
  if (!g_fill[0])
    g_fill[0] = LoadCanvas(L"UI/Basic.img/Tab3/fill0");
  if (!g_fill[1])
    g_fill[1] = LoadCanvas(L"UI/Basic.img/Tab3/fill1");
  if (!g_right[0])
    g_right[0] = LoadCanvas(L"UI/Basic.img/Tab3/right0");
  if (!g_right[1])
    g_right[1] = LoadCanvas(L"UI/Basic.img/Tab3/right1");
}

bool LooksLikeObject(void *value) {
  const DWORD pointer = reinterpret_cast<DWORD>(value);
  return pointer >= 0x00010000 && pointer < 0x7FFF0000 && (pointer & 3) == 0;
}

void EnsureMustSprites() {
  if (!LooksLikeObject(g_mustSelected)) {
    IWzCanvasPtr canvas = LoadCanvas(L"UI/UIWindow.img/Shop/TabBuy/enabled/1");
    g_mustSelected = canvas.Detach();
  }
  if (!LooksLikeObject(g_mustUnselected)) {
    IWzCanvasPtr canvas = LoadCanvas(L"UI/UIWindow.img/Shop/TabBuy/disabled/1");
    g_mustUnselected = canvas.Detach();
  }
}

void SendShopMode(unsigned char mode) {
  void *socket = *reinterpret_cast<void **>(kAddrClientSocket);
  if (!socket)
    return;
  COutPacket packet(kOpcodeShopAction);
  packet.Encode1(mode);
  using SendPacket = void(__fastcall *)(void *, void *, COutPacket *);
  reinterpret_cast<SendPacket>(kAddrSendPacket)(socket, nullptr, &packet);
}

void Blit(IWzCanvas *destination, IWzCanvas *source, int x, int y) {
  if (destination && source) {
    destination->CopyEx(x, y, source, CA_OVERWRITE, 0, 0, 0, 0, 0, 0);
  }
}

void DrawBuybackButton(IWzCanvas *canvas) {
  if (!canvas)
    return;
  EnsureTabSprites();
  const int state = g_buybackMode ? 1 : 0;
  IWzCanvas *left = g_left[state] ? g_left[state].GetInterfacePtr() : nullptr;
  IWzCanvas *fill = g_fill[state] ? g_fill[state].GetInterfacePtr() : nullptr;
  IWzCanvas *right =
      g_right[state] ? g_right[state].GetInterfacePtr() : nullptr;
  IWzCanvasPtr &label =
      g_buybackMode ? (g_labelSelected ? g_labelSelected : g_labelUnselected)
                    : (g_labelUnselected ? g_labelUnselected : g_labelSelected);
  IWzCanvas *labelRaw = label ? label.GetInterfacePtr() : nullptr;
  if (!left || !fill || !right || !labelRaw)
    return;

  Blit(canvas, left, kTabX, kTabY);
  for (int x = kCapWidth; x < kTabWidth - kCapWidth; ++x) {
    Blit(canvas, fill, kTabX + x, kTabY);
  }
  Blit(canvas, right, kTabX + kTabWidth - kCapWidth, kTabY);
  Blit(canvas, labelRaw, kLabelX, kLabelY);
  g_tabAdded = true;
}

void SaveInventoryTab(void *shopDialog) {
  g_savedInventoryTab = -1;
  __try {
    char *sellStrip = *reinterpret_cast<char **>(
        reinterpret_cast<char *>(shopDialog) + kOffSellStrip);
    if (sellStrip)
      g_savedInventoryTab =
          *reinterpret_cast<int *>(sellStrip + kOffTabSelected);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void RestoreInventoryTab(void *shopDialog) {
  const int wanted = g_savedInventoryTab;
  g_savedInventoryTab = -1;
  if (wanted <= 0)
    return;
  __try {
    char *sellStrip = *reinterpret_cast<char **>(
        reinterpret_cast<char *>(shopDialog) + kOffSellStrip);
    if (!sellStrip ||
        wanted >= *reinterpret_cast<int *>(sellStrip + kOffTabCount))
      return;
    using SetSelected = void(__thiscall *)(void *, int);
    reinterpret_cast<SetSelected>(kAddrSetSelected)(sellStrip, wanted);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

bool HasMustList(void *shopDialog) {
  void *array = *reinterpret_cast<void **>(
      reinterpret_cast<char *>(shopDialog) + kOffMustArray);
  return array && *(reinterpret_cast<int *>(array) - 1) != 0;
}

using AddTab = void(__fastcall *)(void *, void *, IWzCanvas *, IWzCanvas *,
                                  int);

void AddBuybackTab(void *shopDialog) {
  if (!shopDialog)
    return;
  EnsureTabSprites();
  void *nativeStrip = *reinterpret_cast<void **>(
      reinterpret_cast<char *>(shopDialog) + kOffTabCtrl);
  if (!nativeStrip)
    return;
  char *strip = reinterpret_cast<char *>(nativeStrip);
  g_strip = nativeStrip;

  int *width = reinterpret_cast<int *>(strip + kOffTabWidthTotal);
  if (*width > kNativeMaxWidth)
    *width = kNativeMaxWidth;

  const bool hasMustNow = HasMustList(shopDialog);
  if (!g_buybackMode) {
    g_shopHadMust = hasMustNow;
  } else if (g_shopHadMust && !hasMustNow) {
    EnsureMustSprites();
    if (LooksLikeObject(g_mustSelected) && LooksLikeObject(g_mustUnselected)) {
      *reinterpret_cast<int *>(strip + kOffTabInUse) = 1;
      *reinterpret_cast<int *>(strip + kOffTabFixedWidth) = kNativeTabWidth;
      g_mustSelected->AddRef();
      g_mustUnselected->AddRef();
      reinterpret_cast<AddTab>(kAddrAddTab)(
          nativeStrip, nullptr, g_mustSelected, g_mustUnselected, kTabDataMust);
    }
  }

  if (g_buybackMode || g_pendingSelect == kTabIndexShop) {
    *reinterpret_cast<int *>(strip + kOffTabSelected) = kTabIndexShop;
  }
  g_pendingSelect = -1;
}

void CloseOpenShopDialog() {
  void *dialog = *reinterpret_cast<void **>(kAddrOpenDlg);
  if (!dialog)
    return;
  __try {
    if (*reinterpret_cast<DWORD *>(dialog) != kVtblShopDlgPrimary)
      return;
    SaveInventoryTab(dialog);
    g_replacingShop = true;
    using Destroy = void(__thiscall *)(void *);
    reinterpret_cast<Destroy>(kAddrCWndDestroy)(dialog);

    void *remaining = *reinterpret_cast<void **>(kAddrOpenDlg);
    if (remaining) {
      char *subobject = reinterpret_cast<char *>(remaining) + 8;
      void **vtable = *reinterpret_cast<void ***>(subobject);
      if (vtable && vtable[0]) {
        using Delete = void(__thiscall *)(void *, int);
        reinterpret_cast<Delete>(vtable[0])(subobject, 1);
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  g_replacingShop = false;
}

using SetShopDlg = void(__fastcall *)(void *, void *, void *);
SetShopDlg setShopDlgOriginal = reinterpret_cast<SetShopDlg>(kAddrSetShopDlg);
void __fastcall SetShopDlgHook(void *self, void *edx, void *packet) {
  setShopDlgOriginal(self, edx, packet);
  __try {
    AddBuybackTab(self);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  __try {
    RestoreInventoryTab(self);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

using OnChildNotify = void(__fastcall *)(void *, void *, int, int, int);
OnChildNotify onChildNotifyOriginal =
    reinterpret_cast<OnChildNotify>(kAddrOnChildNotify);
void __fastcall OnChildNotifyHook(void *self, void *edx, int id, int message,
                                  int index) {
  __try {
    if (message == kNotifyTabClick && id == kCtrlIdBuyTab && g_buybackMode &&
        (index == kTabIndexShop || index == kTabIndexMust)) {
      g_pendingSelect = index;
      SendShopMode(kModeShowShop);
      return;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  onChildNotifyOriginal(self, edx, id, message, index);
}

using OnEvent = void(__fastcall *)(void *, void *, int, int, int, int);
OnEvent onEventOriginal = reinterpret_cast<OnEvent>(kAddrOnEvent);
void __fastcall OnEventHook(void *self, void *edx, int message, int arg, int x,
                            int y) {
  if (message == kMsgLButtonDown && g_tabAdded && x >= kHitX0 && x < kHitX1 &&
      y >= kHitY0 && y < kHitY1) {
    if (!g_buybackMode)
      SendShopMode(kModeShowBuyback);
    return;
  }
  onEventOriginal(self, edx, message, arg, x, y);
}

using CtrlTabDraw = void(__fastcall *)(void *, void *, int, int, int);
CtrlTabDraw ctrlTabDrawOriginal =
    reinterpret_cast<CtrlTabDraw>(kAddrCtrlTabDraw);
void __fastcall CtrlTabDrawHook(void *self, void *edx, int arg1, int arg2,
                                int arg3) {
  int *selected = nullptr;
  int saved = 0;
  __try {
    if (g_buybackMode && self && self == g_strip) {
      selected = reinterpret_cast<int *>(reinterpret_cast<char *>(self) +
                                         kOffTabSelected);
      saved = *selected;
      *selected = -1;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    selected = nullptr;
  }
  ctrlTabDrawOriginal(self, edx, arg1, arg2, arg3);
  if (selected) {
    __try {
      *selected = saved;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }
}

using DrawList = void(__fastcall *)(void *, void *, IWzCanvas *);
DrawList drawListOriginal = reinterpret_cast<DrawList>(kAddrDrawList);
void __fastcall DrawListHook(void *self, void *edx, IWzCanvas *canvas) {
  drawListOriginal(self, edx, canvas);
  __try {
    DrawBuybackButton(canvas);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

using SendClose = void(__fastcall *)(void *, void *);
SendClose sendCloseOriginal = reinterpret_cast<SendClose>(kAddrSendClose);
void __fastcall SendCloseHook(void *self, void *edx) {
  if (!g_replacingShop)
    sendCloseOriginal(self, edx);
}
} // namespace

void HandleModePacket(CInPacket *packet) {
  if (!packet || !packet->CanRead(4))
    return;
  packet->SetOffset(packet->GetOffset() + 2);
  g_buybackMode = packet->Decode<unsigned char>() != 0;
  g_hasSoldItems = packet->Decode<unsigned char>() != 0;
}

void OnBeforeOpenShop() {
  g_loadTries = 0;
  g_tabAdded = false;
  g_strip = nullptr;
  EnsureTabSprites();
  if (*reinterpret_cast<void **>(kAddrOpenDlg))
    CloseOpenShopDialog();
}

void ApplyHooks(bool enable) {
  Memory::SetHook(enable, reinterpret_cast<void **>(&setShopDlgOriginal),
                  SetShopDlgHook);
  Memory::SetHook(enable, reinterpret_cast<void **>(&onChildNotifyOriginal),
                  OnChildNotifyHook);
  Memory::SetHook(enable, reinterpret_cast<void **>(&drawListOriginal),
                  DrawListHook);
  Memory::SetHook(enable, reinterpret_cast<void **>(&ctrlTabDrawOriginal),
                  CtrlTabDrawHook);
  Memory::SetHook(enable, reinterpret_cast<void **>(&onEventOriginal),
                  OnEventHook);
  Memory::SetHook(enable, reinterpret_cast<void **>(&sendCloseOriginal),
                  SendCloseHook);
}
} // namespace ShopBuyback
