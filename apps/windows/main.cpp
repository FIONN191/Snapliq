#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <winrt/base.h>
#include "product.h"
#include "localized-controls.h"
#include "dpi.h"
#include "capture.h"
#include "desktop-services.h"
#include "recording-window.h"
#include "recording-preferences.h"
#include "orb-layout.h"
#include "native-bridge.h"
#include "prompt-vault.h"
#include "windows-version.h"
#include "snapliq_core.h"
#include <algorithm>
#include <thread>
#include <memory>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <sstream>
#include <cmath>
constexpr UINT TRAY=WM_APP+1,CAPTURED=WM_APP+2,OCR_DONE=WM_APP+3,HIT_DONE=WM_APP+4,RECORD_DONE=WM_APP+5,SAVE_READY=WM_APP+6,VAULT_DONE=WM_APP+7;
constexpr int OCR_VAULT=201,OCR_STATUS=202;
constexpr int REGION=100,SCREEN=101,RESTORE=102,SETTINGS=103,QUIT=104,TODAY=105,HIDE=106,COPY=107,SAVE=108,SAVEAS=109,APPLYKEY=110,FOLDER=111,STARTUP=112,WINDOW=113,OCR=114,SMART=115,CONTROLS=116,RECORD=117,PAUSE_RECORD=118,STOP_RECORD=119,CONNECT_CHROME=120,APPLY_RECORD_KEY=121,QUICK_RECORD=122,ORB_SNAP=123,ORB_LOCK=124,ORB_SIZE=125,ORB_SIZE_LABEL=126,ORB_TOGGLE_LOCK=127,LANGUAGE=128,SMART_NAMES=129,SAVE_MENU=130,CANCEL_SHOT=131,DONE_SHOT=132;
const wchar_t* PREFS=L"Software\\Snapliq\\Development";
DWORD readInt(const wchar_t* name,DWORD fallback){DWORD value=0,bytes=sizeof(value);return RegGetValue(HKEY_CURRENT_USER,PREFS,name,RRF_RT_REG_DWORD,nullptr,&value,&bytes)==ERROR_SUCCESS?value:fallback;}
bool hasInt(const wchar_t* name){DWORD value=0,bytes=sizeof(value);return RegGetValue(HKEY_CURRENT_USER,PREFS,name,RRF_RT_REG_DWORD,nullptr,&value,&bytes)==ERROR_SUCCESS;}
void writeInt(const wchar_t* name,DWORD value){HKEY key;if(RegCreateKeyEx(HKEY_CURRENT_USER,PREFS,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS){RegSetValueEx(key,name,0,REG_DWORD,reinterpret_cast<BYTE*>(&value),sizeof(value));RegCloseKey(key);}}
std::wstring readString(const wchar_t* name){wchar_t value[32768]{};DWORD bytes=sizeof(value);if(RegGetValue(HKEY_CURRENT_USER,PREFS,name,RRF_RT_REG_SZ,nullptr,value,&bytes)!=ERROR_SUCCESS)return {};return value;}
void writeString(const wchar_t* name,const std::wstring& value){HKEY key;if(RegCreateKeyEx(HKEY_CURRENT_USER,PREFS,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS){RegSetValueEx(key,name,0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),static_cast<DWORD>((value.size()+1)*sizeof(wchar_t)));RegCloseKey(key);}}
DWORD dateKey(){SYSTEMTIME t;GetLocalTime(&t);return DWORD(t.wYear)*10000+t.wMonth*100+t.wDay;}
RECT asRect(SLRect r){return {LONG(std::floor(r.x)),LONG(std::floor(r.y)),LONG(std::ceil(r.x+r.width)),LONG(std::ceil(r.y+r.height))};}
struct HitResult{RECT rect;POINT point;unsigned generation;};
struct OCRResult{unsigned generation=0;std::wstring text,error;};
struct OCRRequest{unsigned generation=0;Image image;};
enum class SaveStage { idle,naming,writing };
struct SaveJob{
 unsigned generation=0;
 SaveStage stage=SaveStage::naming;
 Image image;
 bool smart=true,saveAs=false;
 SYSTEMTIME time{};
 std::wstring name,target,folder,error;
};
struct Result{unsigned generation=0;std::unique_ptr<Desktop> desktop;std::wstring error;};
struct App {
 HWND host=nullptr,orb=nullptr,overlay=nullptr,settings=nullptr,hotkeyControl=nullptr,recordHotkeyControl=nullptr;
 LocalizedControls settingsLabels;
 enum class OCRPlaceholder { none,loading,startFailed,recognitionError };
 std::thread vaultWorker;
 bool vaultBusy=false;
 std::wstring submittedPrompt,lastVaultText;
 prompt_vault::Result vaultResult=prompt_vault::Result::idle;
 OCRPlaceholder ocrPlaceholder=OCRPlaceholder::none;bool updatingOCRText=false;
 std::vector<WindowTarget> targets;SLRect candidate{};bool candidateValid=false,windowMode=false,hitBusy=false,quitAfterRecord=false;
 ULONGLONG lastHit=0;std::thread hitWorker,ocrWorker;HWND ocrWindow=nullptr,ocrEdit=nullptr;
 NativeBridge bridge;unsigned ocrGeneration=0;bool ocrBusy=false;std::unique_ptr<OCRRequest> pendingOCR;
 DesktopRecorder recorder;std::unique_ptr<RecordingWindow> recordingWindow;bool recordingSessionPending=false;
 unsigned generation=0;NOTIFYICONDATA tray{};std::thread worker;bool busy=false,full=false,selected=false,dragging=false,moving=false,orbDragging=false;int handle=-1;
 DWORD vk=readInt(L"key",'X'),mods=readInt(L"modifiers",MOD_CONTROL|MOD_ALT);
 DWORD recordVK=readInt(L"recordKey",'R'),recordMods=readInt(L"recordModifiers",MOD_CONTROL|MOD_ALT);
 bool orbSnapToEdge=readInt(L"orbSnapToEdge",1)!=0,orbPositionLocked=readInt(L"orbPositionLocked",0)!=0,orbLayoutInProgress=false,settingsDpiChanging=false;
 int orbDiameter=orb_layout::diameter(int(readInt(L"orbSize",48))),settingsScrollOffset=0;
 std::unique_ptr<Desktop> desktop;Image dim;SLRect selection{},original{};POINT start{},orbStart{};RECT orbOrigin{};RECT bar{},modeBar{};
 POINT activePoint{};bool barsHidden=false;
 struct ActionBox{RECT rect;int id;};
 std::vector<ActionBox> actionBoxes;
 SaveStage saveStage=SaveStage::idle;std::thread saveWorker;
 std::wstring folder=readString(L"folder");
 void error(const std::wstring& text){if(overlay)ShowWindow(overlay,SW_HIDE);MessageBox(settings?settings:host,text.c_str(),PRODUCT_NAME,MB_OK|MB_ICONWARNING);if(overlay){ShowWindow(overlay,SW_SHOW);SetForegroundWindow(overlay);}}
 void report(const std::wstring& message){tray.uFlags=NIF_INFO;wcscpy_s(tray.szInfoTitle,PRODUCT_NAME);wcsncpy_s(tray.szInfo,message.c_str(),_TRUNCATE);tray.dwInfoFlags=NIIF_INFO;Shell_NotifyIcon(NIM_MODIFY,&tray);}
 void refreshTrayIcon(){DWORD light=0,bytes=sizeof(light);RegGetValue(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"SystemUsesLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&bytes);tray.hIcon=LoadIcon(GetModuleHandle(nullptr),MAKEINTRESOURCE(light?2:3));tray.uFlags=NIF_ICON;Shell_NotifyIcon(NIM_MODIFY,&tray);}
 void registerKey(){UnregisterHotKey(host,1);if(!RegisterHotKey(host,1,mods|MOD_NOREPEAT,vk))error(tr(L"全局截图快捷键注册失败，请在设置中选择其他组合。",L"Global screenshot shortcut registration failed. Choose another combination in Settings."));}
 void registerRecordingKey(){UnregisterHotKey(host,2);if(!RegisterHotKey(host,2,recordMods|MOD_NOREPEAT,recordVK))error(tr(L"录屏快捷键被占用，请在 Snapliq 设置中修改独立的录屏快捷键。",L"The recording shortcut is already in use. Choose another recording shortcut in Snapliq Settings."));}
 void applyShortcut(bool recording){
  HWND control=recording?recordHotkeyControl:hotkeyControl;WORD key=WORD(SendMessage(control,HKM_GETHOTKEY,0,0));BYTE flags=HIBYTE(key);
  if(!LOBYTE(key)||!(flags&(HOTKEYF_CONTROL|HOTKEYF_ALT))){error(tr(L"快捷键必须包含 Control 或 Alt 和一个按键。",L"A shortcut must include Control or Alt and another key."));return;}
  DWORD nextVK=LOBYTE(key),nextMods=((flags&HOTKEYF_CONTROL)?MOD_CONTROL:0)|((flags&HOTKEYF_ALT)?MOD_ALT:0)|((flags&HOTKEYF_SHIFT)?MOD_SHIFT:0);
  if(nextVK==(recording?vk:recordVK)&&nextMods==(recording?mods:recordMods)){error(tr(L"截图和录屏必须使用不同的快捷键。",L"Screenshot and recording shortcuts must be different."));return;}
  DWORD& currentVK=recording?recordVK:vk;DWORD& currentMods=recording?recordMods:mods;int id=recording?2:1;
  UnregisterHotKey(host,id);
  if(!RegisterHotKey(host,id,nextMods|MOD_NOREPEAT,nextVK)){
   bool restored=RegisterHotKey(host,id,currentMods|MOD_NOREPEAT,currentVK)!=FALSE;
   BYTE restoredFlags=((currentMods&MOD_CONTROL)?HOTKEYF_CONTROL:0)|((currentMods&MOD_ALT)?HOTKEYF_ALT:0)|((currentMods&MOD_SHIFT)?HOTKEYF_SHIFT:0);
   SendMessage(control,HKM_SETHOTKEY,MAKEWORD(currentVK,restoredFlags),0);
   error(restored?tr(L"快捷键不可用，已恢复原快捷键。",L"This shortcut is unavailable. The previous shortcut has been restored."):tr(L"快捷键注册失败，原快捷键也被占用。请重新选择。",L"The new and previous shortcuts are both unavailable. Choose another combination."));return;
  }
  currentVK=nextVK;currentMods=nextMods;writeInt(recording?L"recordKey":L"key",currentVK);writeInt(recording?L"recordModifiers":L"modifiers",currentMods);
 }
 void refreshOrb(){ShowWindow(orb,((!recorder.active()||SetWindowDisplayAffinity(orb,WDA_EXCLUDEFROMCAPTURE))&&!busy&&!overlay&&!readInt(L"orbHidden",0)&&readInt(L"orbDate",0)!=dateKey())?SW_SHOWNOACTIVATE:SW_HIDE);}
 void positionOrb(int x,int y,HMONITOR monitor,bool snap,bool persist,int dockedEdge=-1){
  if(!orb||orbLayoutInProgress)return;
  MONITORINFO info{sizeof(info)};if(!GetMonitorInfo(monitor,&info))return;
  const auto& r=info.rcWork;const orb_layout::Rect work{int(r.left),int(r.top),int(r.right),int(r.bottom)};const auto dpi=monitorDpi(monitor);
  auto p=orb_layout::place(x,y,orbDiameter,dpi,work,snap,dockedEdge);
  orbLayoutInProgress=true;
  // Do not use SWP_SHOWWINDOW: preferences also apply while the orb is disabled.
  SetWindowPos(orb,HWND_TOPMOST,p.x,p.y,p.size,p.size,SWP_NOACTIVATE);
  auto region=CreateEllipticRgn(0,0,p.size,p.size);if(region&&!SetWindowRgn(orb,region,TRUE))DeleteObject(region);InvalidateRect(orb,nullptr,FALSE);
  orbLayoutInProgress=false;
  if(persist){
   writeInt(L"orbX",DWORD(p.x));writeInt(L"orbY",DWORD(p.y));
   const int edge=orb_layout::edgeOf(p,orbDiameter,dpi,work);writeInt(L"orbWasDocked",edge>=0);writeInt(L"orbDockedEdge",DWORD(edge));
  }
 }
 void placeOrb(bool saved=true){
  POINT p{LONG(readInt(L"orbX",200)),LONG(readInt(L"orbY",200))};
  auto monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);MONITORINFO info{sizeof(info)};if(!GetMonitorInfo(monitor,&info))return;
  if(!saved){const int size=orb_layout::pixels(orbDiameter,monitorDpi(monitor));p={info.rcWork.right-size-12,info.rcWork.bottom-size-120};}
  // Restore free positions exactly. Re-anchor only a genuinely docked orb;
  // enabling snap while locked must not move a free orb on the next restart.
  const bool restoreDock=saved&&orbSnapToEdge&&!orbPositionLocked&&readInt(L"orbWasDocked",0)!=0;
  positionOrb(p.x,p.y,monitor,restoreDock,true,int(readInt(L"orbDockedEdge",DWORD(-1))));
 }
 void adjustOrb(bool preserveCenter){
  RECT r;if(!orb||!GetWindowRect(orb,&r))return;
  POINT center{(r.left+r.right)/2,(r.top+r.bottom)/2};auto monitor=MonitorFromPoint(center,MONITOR_DEFAULTTONEAREST);
  int size=orb_layout::pixels(orbDiameter,monitorDpi(monitor));
  positionOrb(preserveCenter?center.x-size/2:r.left,preserveCenter?center.y-size/2:r.top,monitor,orbSnapToEdge&&!orbPositionLocked,true);
 }
 void setOrbSize(){
  const int next=orb_layout::diameter(int(SendDlgItemMessage(settings,ORB_SIZE,TBM_GETPOS,0,0)));
  auto label=std::to_wstring(next)+L" DIP";SetDlgItemText(settings,ORB_SIZE_LABEL,label.c_str());
  if(next==orbDiameter)return;orbDiameter=next;writeInt(L"orbSize",DWORD(next));adjustOrb(true);
 }
 void updateSettingsScroll(){
  if(!settings||settingsDpiChanging)return;RECT r;GetClientRect(settings,&r);
  const int contentHeight=dip(settings,696),next=std::clamp(settingsScrollOffset,0,std::max(0,contentHeight-int(r.bottom)));
  SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS};info.nMin=0;info.nMax=contentHeight-1;info.nPage=UINT(std::max(1L,r.bottom));info.nPos=next;
  SetScrollInfo(settings,SB_VERT,&info,TRUE);
  if(next!=settingsScrollOffset){ScrollWindowEx(settings,0,settingsScrollOffset-next,nullptr,nullptr,nullptr,nullptr,SW_SCROLLCHILDREN|SW_INVALIDATE|SW_ERASE);settingsScrollOffset=next;}
 }
 void scrollSettings(int requested){
  RECT r;GetClientRect(settings,&r);const int next=std::clamp(requested,0,std::max(0,dip(settings,696)-int(r.bottom)));
  if(next==settingsScrollOffset)return;
  ScrollWindowEx(settings,0,settingsScrollOffset-next,nullptr,nullptr,nullptr,nullptr,SW_SCROLLCHILDREN|SW_INVALIDATE|SW_ERASE);settingsScrollOffset=next;
  SetScrollPos(settings,SB_VERT,next,TRUE);UpdateWindow(settings);
 }
 void fitSettings(){
  RECT r;GetWindowRect(settings,&r);MONITORINFO info{sizeof(info)};GetMonitorInfo(MonitorFromWindow(settings,MONITOR_DEFAULTTONEAREST),&info);
  const int margin=dip(settings,8),height=std::min<int>(r.bottom-r.top,info.rcWork.bottom-info.rcWork.top-margin*2);
  const int top=std::clamp<int>(r.top,info.rcWork.top+margin,std::max(info.rcWork.top+margin,info.rcWork.bottom-height-margin));
  SetWindowPos(settings,nullptr,r.left,top,r.right-r.left,height,SWP_NOZORDER|SWP_NOACTIVATE);updateSettingsScroll();
 }
 void popup(bool orbMenu){
  HMENU menu=CreatePopupMenu();
  if(orbMenu){AppendMenu(menu,MF_STRING,TODAY,tr(L"仅今天停用",L"Disable for today"));AppendMenu(menu,MF_STRING,HIDE,tr(L"停用",L"Disable"));AppendMenu(menu,MF_SEPARATOR,0,nullptr);AppendMenu(menu,MF_STRING|(orbPositionLocked?MF_CHECKED:MF_UNCHECKED),ORB_TOGGLE_LOCK,tr(L"锁定当前位置",L"Lock current position"));}
  else{AppendMenu(menu,MF_STRING,REGION,tr(L"区域截图",L"Capture region"));AppendMenu(menu,MF_STRING,SCREEN,tr(L"当前屏幕截图",L"Capture current screen"));AppendMenu(menu,MF_STRING,WINDOW,tr(L"窗口截图",L"Capture window"));AppendMenu(menu,MF_STRING,RESTORE,tr(L"显示悬浮球",L"Show floating orb"));}
  if(!orbMenu){if(!recordingSessionPending)AppendMenu(menu,MF_STRING,QUICK_RECORD,tr(L"快速录制当前屏幕",L"Quick record current screen"));AppendMenu(menu,MF_STRING,RECORD,recorder.active()?tr(L"显示录屏控制条",L"Show recording controls"):tr(L"屏幕录制…",L"Screen recording…"));if(recorder.active()){AppendMenu(menu,MF_STRING,PAUSE_RECORD,recorder.paused()?tr(L"继续录屏",L"Resume recording"):tr(L"暂停录屏",L"Pause recording"));AppendMenu(menu,MF_STRING,STOP_RECORD,tr(L"停止并保存录屏",L"Stop and save recording"));}}
  AppendMenu(menu,MF_SEPARATOR,0,nullptr);AppendMenu(menu,MF_STRING,SETTINGS,tr(L"设置",L"Settings"));
  if(!orbMenu){AppendMenu(menu,MF_SEPARATOR,0,nullptr);AppendMenu(menu,MF_STRING,QUIT,tr(L"退出 Snapliq",L"Quit Snapliq"));}
  POINT point;GetCursorPos(&point);SetForegroundWindow(host);int action=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,host,nullptr);
  DestroyMenu(menu);PostMessage(host,WM_NULL,0,0);if(action)command(action);
 }
 void capture(bool screen,bool window=false){
  if(busy||overlay)return;busy=true;full=screen;windowMode=window;targets=desktopWindows();candidateValid=false;if(settings)ShowWindow(settings,SW_HIDE);refreshOrb();
  if(worker.joinable())worker.join();
  // Owned windows are hidden and display-affinity excluded. WGC does not depend on Chrome.
  DwmFlush();
  const auto requestedGeneration=++generation;
  worker=std::thread([this,requestedGeneration]{
   auto result=new Result;result->generation=requestedGeneration;
   try{result->desktop=std::make_unique<Desktop>(captureDesktop());}
   catch(const winrt::hresult_error& e){result->error=e.message().c_str();}
   catch(const std::exception& e){std::string m=e.what();result->error.assign(m.begin(),m.end());}
   if(!PostMessage(host,CAPTURED,0,reinterpret_cast<LPARAM>(result)))delete result;
  });
 }
 void showCapture(Result* raw){
  std::unique_ptr<Result> result(raw);busy=false;
  if(result->generation!=generation){refreshOrb();return;}
  if(!result->error.empty()){refreshOrb();error(result->error);return;}
  desktop=std::move(result->desktop);dim=desktop->image;
  for(size_t i=0;i<dim.bgra.size();i+=4){dim.bgra[i]=uint8_t(dim.bgra[i]*0.55);dim.bgra[i+1]=uint8_t(dim.bgra[i+1]*0.55);dim.bgra[i+2]=uint8_t(dim.bgra[i+2]*0.55);}
  selected=false;selection={};candidateValid=false;dragging=false;barsHidden=false;
  GetCursorPos(&activePoint);activePoint.x-=desktop->bounds.left;activePoint.y-=desktop->bounds.top;
  if(full){POINT p;GetCursorPos(&p);MONITORINFO info{sizeof(info)};GetMonitorInfo(MonitorFromPoint(p,MONITOR_DEFAULTTOPRIMARY),&info);
   selection={double(info.rcMonitor.left-desktop->bounds.left),double(info.rcMonitor.top-desktop->bounds.top),double(info.rcMonitor.right-info.rcMonitor.left),double(info.rcMonitor.bottom-info.rcMonitor.top)};selected=true;}
  overlay=CreateWindowEx(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,L"SnapliqOverlay",PRODUCT_NAME,WS_POPUP,desktop->bounds.left,desktop->bounds.top,desktop->image.width,desktop->image.height,host,nullptr,GetModuleHandle(nullptr),nullptr);
  SetWindowDisplayAffinity(overlay,WDA_EXCLUDEFROMCAPTURE);ShowWindow(overlay,SW_SHOW);SetForegroundWindow(overlay);SetFocus(overlay);refreshOrb();
 }
 void closeCapture(){
  ++generation;saveStage=SaveStage::idle;dragging=false;actionBoxes.clear();
  if(overlay){auto w=overlay;overlay=nullptr;DestroyWindow(w);}desktop.reset();dim={};selected=false;refreshOrb();
 }
 bool canExport()const{return desktop&&(selected||!windowMode)&&!dragging&&saveStage==SaveStage::idle;}
 MONITORINFO currentMonitor()const{
  MONITORINFO info{sizeof(info)};
  POINT location{desktop->bounds.left+activePoint.x,desktop->bounds.top+activePoint.y};
  GetMonitorInfo(MonitorFromPoint(location,MONITOR_DEFAULTTONEAREST),&info);return info;
 }
 SLRect currentRect()const{
  if(selected)return selection;
  auto r=currentMonitor().rcMonitor;
  return {double(r.left-desktop->bounds.left),double(r.top-desktop->bounds.top),double(r.right-r.left),double(r.bottom-r.top)};
 }
 Image current(){
  if(!canExport())throw winrt::hresult_error(E_FAIL,tr(L"请先选择截图区域。",L"Select a region first."));
  return cropImage(desktop->image,asRect(currentRect()));
 }
 std::wstring choosePath(bool directory,const std::wstring& name={}){
  if(overlay)ShowWindow(overlay,SW_HIDE);
  std::wstring result;
  try{
   if(directory){
    auto dialog=winrt::create_instance<IFileOpenDialog>(CLSID_FileOpenDialog);DWORD flags;dialog->GetOptions(&flags);dialog->SetOptions(flags|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);
    if(SUCCEEDED(dialog->Show(settings?settings:host))){winrt::com_ptr<IShellItem> item;dialog->GetResult(item.put());PWSTR path;item->GetDisplayName(SIGDN_FILESYSPATH,&path);result=path;CoTaskMemFree(path);}
   }else{
    auto dialog=winrt::create_instance<IFileSaveDialog>(CLSID_FileSaveDialog);COMDLG_FILTERSPEC filter{tr(L"PNG 图片",L"PNG image"),L"*.png"};dialog->SetFileTypes(1,&filter);dialog->SetDefaultExtension(L"png");winrt::check_hresult(dialog->SetFileName(name.c_str()));
    DWORD flags=0;winrt::check_hresult(dialog->GetOptions(&flags));
    winrt::check_hresult(dialog->SetOptions((flags|FOS_FORCEFILESYSTEM)&~FOS_OVERWRITEPROMPT));
    dialog->SetTitle(tr(L"保存截图（同名时自动编号）",L"Save screenshot (duplicates are numbered)"));
    if(!folder.empty()){winrt::com_ptr<IShellItem> dir;if(SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(),nullptr,IID_PPV_ARGS(dir.put()))))dialog->SetFolder(dir.get());}
    if(SUCCEEDED(dialog->Show(host))){winrt::com_ptr<IShellItem> item;dialog->GetResult(item.put());PWSTR path;item->GetDisplayName(SIGDN_FILESYSPATH,&path);result=path;CoTaskMemFree(path);}
   }
  }catch(const winrt::hresult_error& e){error(e.message().c_str());}
  if(overlay){ShowWindow(overlay,SW_SHOW);SetForegroundWindow(overlay);}return result;
 }
 void runSaveJob(std::unique_ptr<SaveJob> job){
  saveStage=job->stage;
  if(overlay)InvalidateRect(overlay,nullptr,FALSE);
  if(saveWorker.joinable())saveWorker.join();
  saveWorker=std::thread([owner=host,job=std::move(job)]()mutable{
   bool initialized=false;
   try{
    winrt::init_apartment(winrt::apartment_type::multi_threaded);initialized=true;
    if(job->stage==SaveStage::naming)job->name=screenshotName(job->image,job->smart,job->time);
    else saveUniqueImage(job->image,job->target);
   }catch(const winrt::hresult_error& e){job->error=e.message().c_str();}
   catch(const std::exception& e){std::string m=e.what();job->error.assign(m.begin(),m.end());}
   if(initialized)winrt::uninit_apartment();
   auto result=job.release();
   if(!PostMessage(owner,SAVE_READY,0,reinterpret_cast<LPARAM>(result)))delete result;
  });
 }
 void save(bool saveAs){
  if(!canExport())return;
  try{
   if(!saveAs&&folder.empty()){
    auto dir=choosePath(true);if(dir.empty()||!canExport())return;
    folder=dir;writeString(L"folder",folder);
   }
   auto job=std::make_unique<SaveJob>();
   job->generation=generation;job->image=current();job->saveAs=saveAs;job->folder=folder;
   job->smart=readInt(L"smartScreenshotNames",1)!=0;GetLocalTime(&job->time);
   runSaveJob(std::move(job));
  }catch(const winrt::hresult_error& e){saveStage=SaveStage::idle;error(e.message().c_str());}
  catch(const std::exception& e){saveStage=SaveStage::idle;std::string m=e.what();error(std::wstring(m.begin(),m.end()));}
 }
 void completeSave(std::unique_ptr<SaveJob> job){
  if(job->generation!=generation||!overlay||saveStage!=job->stage)return;
  try{
   if(!job->error.empty()){
    saveStage=SaveStage::idle;InvalidateRect(overlay,nullptr,FALSE);
    error(job->error+tr(L"\n请检查磁盘连接、权限和可用空间，或选择其他位置。",L"\nCheck the drive, permissions and free space, or choose another location."));return;
   }
   if(job->stage==SaveStage::writing){closeCapture();report(tr(L"已保存图片",L"Image saved"));return;}
   if(job->saveAs){
    job->target=choosePath(false,job->name);
    if(job->generation!=generation||!overlay)return;
    if(job->target.empty()){saveStage=SaveStage::idle;InvalidateRect(overlay,nullptr,FALSE);return;}
   }else job->target=(std::filesystem::path(job->folder)/job->name).wstring();
   job->stage=SaveStage::writing;runSaveJob(std::move(job));
  }catch(const std::exception& e){saveStage=SaveStage::idle;std::string m=e.what();error(std::wstring(m.begin(),m.end()));}
 }
 void copied(){
  if(!canExport())return;
  try{copyImage(host,current());closeCapture();report(tr(L"已复制图片",L"Image copied"));}
  catch(const winrt::hresult_error& e){error(e.message().c_str());}catch(const std::exception& e){std::string m=e.what();error(std::wstring(m.begin(),m.end()));}
 }
 void drawImage(HDC dc,const Image& image){
  BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=image.width;info.bmiHeader.biHeight=-image.height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
  SetDIBitsToDevice(dc,0,0,image.width,image.height,0,0,0,image.height,image.bgra.data(),&info,DIB_RGB_COLORS);
 }
 void paintBars(HDC dc,UINT dpi){
  actionBoxes.clear();bar={};modeBar={};
  if(barsHidden&&saveStage==SaveStage::idle)return;
  auto d=[dpi](int n){return MulDiv(n,int(dpi),96);};
  auto info=currentMonitor();
  if(selected){
   POINT mid{LONG(desktop->bounds.left+selection.x+selection.width/2),LONG(desktop->bounds.top+selection.y+selection.height/2)};
   GetMonitorInfo(MonitorFromPoint(mid,MONITOR_DEFAULTTONEAREST),&info);
  }
  RECT work=info.rcWork;OffsetRect(&work,-desktop->bounds.left,-desktop->bounds.top);InflateRect(&work,-d(8),-d(8));
  const int center=(work.left+work.right)/2,maxWidth=std::max(1,int(work.right-work.left));
  const int modeWidth=std::min(maxWidth,d(474));
  modeBar={center-modeWidth/2,work.top+d(6),center-modeWidth/2+modeWidth,work.top+d(48)};
  auto background=[&](const RECT& r){
   auto fill=CreateSolidBrush(RGB(34,35,38));auto oldBrush=SelectObject(dc,fill);
   auto pen=CreatePen(PS_SOLID,1,RGB(105,107,112));auto oldPen=SelectObject(dc,pen);
   RoundRect(dc,r.left,r.top,r.right,r.bottom,d(22),d(22));
   SelectObject(dc,oldBrush);SelectObject(dc,oldPen);DeleteObject(fill);DeleteObject(pen);
  };
  auto label=[&](const wchar_t* text,RECT rect,bool enabled=true){
   auto previous=SetTextColor(dc,enabled?RGB(248,248,248):RGB(175,175,180));
   DrawTextW(dc,text,-1,&rect,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
   SetTextColor(dc,previous);
  };
  background(modeBar);
  RECT capture=modeBar,record=modeBar,scope=modeBar;
  capture.right=modeBar.left+modeWidth*24/100;record.left=capture.right;
  scope.left=record.right=modeBar.left+modeWidth*56/100;
  const bool idle=saveStage==SaveStage::idle;
  label(tr(L"截图",L"Screenshot"),capture,idle);
  label(tr(L"屏幕录制",L"Screen recording"),record,idle);
  label(selected?tr(L"当前选区",L"Selection"):(windowMode?tr(L"请点选窗口",L"Select a window"):
        tr(L"当前屏幕 · 拖动框选",L"Current screen · Drag to select")),scope);
  if(idle){actionBoxes.push_back({capture,REGION});actionBoxes.push_back({record,RECORD});}
  if(dragging)return;
  struct Item{int id;const wchar_t* title;int width=0;};
  std::vector<Item> items;
  if(idle){
   items={{OCR,tr(L"提取文字",L"Extract text")},{COPY,tr(L"复制",L"Copy")},{SAVE,tr(L"保存",L"Save")},
          {SAVE_MENU,L"▾"},{SAVEAS,tr(L"另存为…",L"Save as…")},{CANCEL_SHOT,tr(L"取消",L"Cancel")},{DONE_SHOT,tr(L"完成 ↵",L"Done ↵")}};
  }else if(saveStage==SaveStage::naming){
   items={{0,tr(L"正在生成文件名…",L"Preparing filename…")},{CANCEL_SHOT,tr(L"取消",L"Cancel")}};
  }else items={{0,tr(L"正在保存图片…",L"Saving image…")}};
  const int padding=std::min(d(8),maxWidth/4),rowHeight=d(34);
  std::vector<int> lines{0};
  for(auto& item:items){
   SIZE size{};GetTextExtentPoint32W(dc,item.title,lstrlenW(item.title),&size);
   item.width=std::min(maxWidth-2*padding,std::max(d(30),int(size.cx)+d(item.id==SAVE_MENU?14:24)));
   if(lines.back()>0&&lines.back()+item.width>maxWidth-2*padding)lines.push_back(0);
   lines.back()+=item.width;
  }
  const int width=*std::max_element(lines.begin(),lines.end())+2*padding,height=int(lines.size())*rowHeight+d(10);
  if(!selected){
   bar={center-width/2,modeBar.bottom+d(8),center-width/2+width,modeBar.bottom+d(8)+height};
  }else{
   SLRect visible{double(work.left),double(desktop->image.height-work.bottom),double(maxWidth),double(work.bottom-work.top)};
   auto p=sl_toolbar({selection.x,desktop->image.height-selection.y-selection.height,selection.width,selection.height},visible,width,height,d(12));
   bar=asRect({p.x,desktop->image.height-p.y-p.height,p.width,p.height});
   RECT overlap{};if(IntersectRect(&overlap,&modeBar,&bar))OffsetRect(&bar,0,modeBar.bottom+d(8)-bar.top);
  }
  background(bar);
  size_t line=0;int used=0;
  for(const auto& item:items){
   if(used>=lines[line]){++line;used=0;}
   const int x=bar.left+(width-lines[line])/2+used,y=bar.top+d(5)+int(line)*rowHeight;
   RECT box{x,y,x+item.width,y+rowHeight};
   const bool enabled=!item.id||item.id==CANCEL_SHOT||canExport();
   label(item.title,box,enabled);
   if(enabled&&item.id)actionBoxes.push_back({box,item.id});
   used+=item.width;
  }
 }
 bool toolbarClick(POINT p){
  if(!PtInRect(&modeBar,p)&&!PtInRect(&bar,p))return false;
  int action=0;
  for(const auto& item:actionBoxes)if(PtInRect(&item.rect,p)){action=item.id;break;}
  if(action==CANCEL_SHOT){if(saveStage!=SaveStage::writing)closeCapture();return true;}
  if(saveStage!=SaveStage::idle)return true;
  if(action==REGION){
   windowMode=false;selected=false;selection={};candidateValid=false;activePoint=p;InvalidateRect(overlay,nullptr,FALSE);
  }else if(action==RECORD){closeCapture();command(RECORD);}
  else if(action==SAVE_MENU){
   HMENU menu=CreatePopupMenu();
   AppendMenu(menu,MF_STRING,SAVE,tr(L"保存",L"Save"));
   AppendMenu(menu,MF_STRING,SAVEAS,tr(L"另存为…",L"Save as…"));
   AppendMenu(menu,MF_STRING,FOLDER,tr(L"默认保存位置设置",L"Default save folder…"));
   POINT global=p;ClientToScreen(overlay,&global);
   int cmd=TrackPopupMenu(menu,TPM_RETURNCMD,global.x,global.y,0,overlay,nullptr);DestroyMenu(menu);
   if(cmd)command(cmd);
  }else if(action)command(action==DONE_SHOT?COPY:action);
  return true;
 }
 void paint(HDC dc){
  if(!desktop)return;drawImage(dc,dim);
  POINT location{activePoint.x+desktop->bounds.left,activePoint.y+desktop->bounds.top};if(selected)location={LONG(desktop->bounds.left+selection.x+selection.width/2),LONG(desktop->bounds.top+selection.y+selection.height/2)};
  auto dpi=monitorDpi(MonitorFromPoint(location,MONITOR_DEFAULTTONEAREST));auto d=[dpi](int value){return MulDiv(value,int(dpi),96);};
  auto font=CreateFont(-d(13),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe UI");auto previousFont=SelectObject(dc,font);
  SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));
  if(!selected&&candidateValid){auto r=asRect(candidate);auto pen=CreatePen(PS_SOLID,2,RGB(255,255,255));auto old=SelectObject(dc,pen);auto brush=SelectObject(dc,GetStockObject(NULL_BRUSH));Rectangle(dc,r.left,r.top,r.right,r.bottom);SelectObject(dc,brush);SelectObject(dc,old);DeleteObject(pen);}
  if(selected){
   auto r=asRect(selection);SaveDC(dc);IntersectClipRect(dc,r.left,r.top,r.right,r.bottom);drawImage(dc,desktop->image);RestoreDC(dc,-1);
   auto pen=CreatePen(PS_SOLID,1,RGB(255,255,255));auto old=SelectObject(dc,pen);auto brush=SelectObject(dc,GetStockObject(NULL_BRUSH));Rectangle(dc,r.left,r.top,r.right,r.bottom);
   for(auto p:std::vector<POINT>{{r.left,r.top},{(r.left+r.right)/2,r.top},{r.right,r.top},{r.right,(r.top+r.bottom)/2},{r.right,r.bottom},{(r.left+r.right)/2,r.bottom},{r.left,r.bottom},{r.left,(r.top+r.bottom)/2}})Ellipse(dc,p.x-d(4),p.y-d(4),p.x+d(4),p.y+d(4));
   SelectObject(dc,brush);SelectObject(dc,old);DeleteObject(pen);
   auto text=std::to_wstring(r.right-r.left)+L" × "+std::to_wstring(r.bottom-r.top)+L" px";
   RECT label{r.left,std::max(0L,r.top-28),r.left+190,std::max(0L,r.top-28)+26};FillRect(dc,&label,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));DrawText(dc,text.c_str(),-1,&label,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
  }
  paintBars(dc,dpi);
  SelectObject(dc,previousFont);DeleteObject(font);
 }
 void down(POINT p){
  if(toolbarClick(p)||saveStage!=SaveStage::idle)return;
  activePoint=p;
  start=p;original=selection;handle=selected?sl_handle(selection,{double(p.x),double(p.y)},9):-1;
  moving=selected&&handle<0&&sl_contains(selection,{double(p.x),double(p.y)});dragging=true;SetCapture(overlay);
  if(!moving&&handle<0){selected=false;selection={};}
 }
 void move(POINT p){
  if(!desktop)return;
  if(saveStage!=SaveStage::idle)return;
  if(!dragging){
   if(PtInRect(&modeBar,p)||PtInRect(&bar,p))return;
   if(!selected){
    auto previous=currentMonitor().rcMonitor;activePoint=p;
    auto current=currentMonitor().rcMonitor;
    if(!EqualRect(&previous,&current))InvalidateRect(overlay,nullptr,FALSE);
   }
   hover(p);return;
  }
  SLPoint delta{double(p.x-start.x),double(p.y-start.y)};
  if(std::hypot(delta.x,delta.y)<3&&!selected)return;
  if(handle>=0)selection=sl_resize(original,delta,handle,1);
  else if(moving)selection={original.x+delta.x,original.y+delta.y,original.width,original.height};
  else selection=sl_normalize({double(start.x),double(start.y)},{double(p.x),double(p.y)});
  selection=sl_clamp(selection,{0,0,double(desktop->image.width),double(desktop->image.height)});selected=selection.width>=1&&selection.height>=1;InvalidateRect(overlay,nullptr,FALSE);
 }
 void hover(POINT p){
  if(selected||(!windowMode&&!readInt(L"smart",0)))return;
  POINT point{p.x+desktop->bounds.left,p.y+desktop->bounds.top};auto target=std::find_if(targets.begin(),targets.end(),[&](const WindowTarget& t){return PtInRect(&t.bounds,point);});
  candidateValid=target!=targets.end();if(!candidateValid){InvalidateRect(overlay,nullptr,FALSE);return;}
  candidate={double(target->bounds.left-desktop->bounds.left),double(target->bounds.top-desktop->bounds.top),double(target->bounds.right-target->bounds.left),double(target->bounds.bottom-target->bounds.top)};
  InvalidateRect(overlay,nullptr,FALSE);
  if(!readInt(L"controls",0)||hitBusy||GetTickCount64()-lastHit<100)return;
  hitBusy=true;lastHit=GetTickCount64();if(hitWorker.joinable())hitWorker.join();auto window=target->window;auto token=generation;
  hitWorker=std::thread([this,window,point,token]{winrt::init_apartment(winrt::apartment_type::multi_threaded);auto result=new HitResult{{},point,token};try{result->rect=controlCandidate(window,point);}catch(...){}if(!PostMessage(host,HIT_DONE,0,reinterpret_cast<LPARAM>(result)))delete result;winrt::uninit_apartment();});
 }
 using VaultResult=prompt_vault::Result;
 std::wstring currentOCRText() const {
  if(!ocrEdit || ocrPlaceholder!=OCRPlaceholder::none)return {};
  std::wstring value(static_cast<size_t>(GetWindowTextLengthW(ocrEdit))+1,L'\0');
  value.resize(static_cast<size_t>(GetWindowTextW(ocrEdit,value.data(),int(value.size()))));
  constexpr auto spaces=L" \t\r\n\u3000";
  auto first=value.find_first_not_of(spaces);
  if(first==value.npos)return {};
  return value.substr(first,value.find_last_not_of(spaces)-first+1);
 }
 const wchar_t* vaultMessage() const {
  switch(vaultResult){
   case VaultResult::saving:return tr(L"正在保存提示词…",L"Saving prompt…");
   case VaultResult::saved:return tr(L"已存入「快速提示词」",L"Saved to Quick Prompts");
   case VaultResult::duplicate:return tr(L"「快速提示词」中已存在",L"Already in Quick Prompts");
   case VaultResult::missing:return tr(L"请先安装 Prompt Vault Pro 1.0.24 或更高版本。",L"Install Prompt Vault Pro 1.0.24 or later.");
   case VaultResult::unavailable:return tr(L"请打开 Prompt Vault Pro 1.0.24 或更高版本后重试。",L"Open Prompt Vault Pro 1.0.24 or later and retry.");
   case VaultResult::tooLong:return tr(L"文字超过 1 MB，请分段保存。",L"Text exceeds 1 MB. Save in parts.");
   case VaultResult::unconfirmed:return tr(L"未收到保存确认，请重试。",L"No confirmation. Please retry.");
   case VaultResult::failed:return tr(L"保存失败，文字已保留。",L"Save failed. Your text is still here.");
   default:return L"";
  }
 }
 void refreshOCRActions(){
  if(!ocrWindow)return;
  const auto body=currentOCRText();
  const bool content=!body.empty();
  EnableWindow(GetDlgItem(ocrWindow,1),content);
  EnableWindow(GetDlgItem(ocrWindow,OCR_VAULT),content&&!vaultBusy&&body!=lastVaultText);
  SetDlgItemText(ocrWindow,OCR_STATUS,vaultMessage());
 }
 void layoutOCR(int width,int height){
  if(!ocrEdit||!ocrWindow)return;
  auto px=[&](int v){return dip(ocrWindow,v);};
  const bool stacked=width<px(600);
  int left=px(15),buttonsY=height-px(45),labelY=buttonsY-px(stacked?43:3);
  int copyX=width-px(115),saveX=copyX-px(222);
  MoveWindow(ocrEdit,left,left,std::max(1,width-px(30)),std::max(1,labelY-px(25)),TRUE);
  MoveWindow(GetDlgItem(ocrWindow,OCR_STATUS),left,labelY,std::max(1,(stacked?width-left:saveX-px(10))-left),px(38),TRUE);
  MoveWindow(GetDlgItem(ocrWindow,OCR_VAULT),saveX,buttonsY,px(212),px(30),TRUE);
  MoveWindow(GetDlgItem(ocrWindow,1),copyX,buttonsY,px(100),px(30),TRUE);
 }
 void addOCRControls(){
  const auto instance=GetModuleHandleW(nullptr);
  CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_NOPREFIX,0,0,0,0,ocrWindow,reinterpret_cast<HMENU>(OCR_STATUS),instance,nullptr);
  CreateWindowW(L"BUTTON",tr(L"保存至 Prompt Vault Pro",L"Save to Prompt Vault Pro"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,0,0,ocrWindow,reinterpret_cast<HMENU>(OCR_VAULT),instance,nullptr);
  CreateWindowW(L"BUTTON",tr(L"复制文本",L"Copy text"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,0,0,ocrWindow,reinterpret_cast<HMENU>(1),instance,nullptr);
  RECT r{};GetClientRect(ocrWindow,&r);layoutOCR(r.right,r.bottom);
  refreshOCRActions();
 }
 void finishVaultSave(unsigned token,VaultResult result){
  vaultBusy=false;
  if(ocrWindow && token==ocrGeneration){
   if(result==VaultResult::saved||result==VaultResult::duplicate)lastVaultText=submittedPrompt;
   vaultResult=currentOCRText()==submittedPrompt?result:VaultResult::idle;
  }
  submittedPrompt.clear();
  refreshOCRActions();
 }
 void savePrompt(){
  if(vaultBusy||!ocrWindow)return;
  auto body=currentOCRText();
  if(body.empty()||body==lastVaultText)return;
  if(vaultWorker.joinable())vaultWorker.join();
  vaultBusy=true;vaultResult=VaultResult::saving;submittedPrompt=body;
  refreshOCRActions();
  try{
   vaultWorker=std::thread([owner=host,token=ocrGeneration,value=std::move(body)]{
    const auto result=prompt_vault::save(value);
    PostMessage(owner,VAULT_DONE,token,static_cast<LPARAM>(result));
   });
  }catch(const std::exception&){finishVaultSave(ocrGeneration,VaultResult::failed);}
 }
 void setOCRPlaceholder(OCRPlaceholder value){
  ocrPlaceholder=value;if(!ocrEdit||value==OCRPlaceholder::none||value==OCRPlaceholder::recognitionError)return;
  updatingOCRText=true;
  SetWindowText(ocrEdit,value==OCRPlaceholder::loading?tr(L"正在本地识别中文和英文…",L"Recognizing Chinese and English locally…"):tr(L"无法启动文字识别，请重新截图后重试。",L"Could not start text recognition. Capture a new region and try again."));
  updatingOCRText=false;refreshOCRActions();
 }
 void changeLanguage(){
  const auto index=SendDlgItemMessage(settings,LANGUAGE,CB_GETCURSEL,0,0);if(index==CB_ERR)return;
  const auto next=index==1?localization::Language::english:localization::Language::simplifiedChinese;
  if(next==localization::language())return;
  const std::wstring value=localization::preference(next);HKEY key=nullptr;
  auto status=RegCreateKeyEx(HKEY_CURRENT_USER,PREFS,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr);
  if(status==ERROR_SUCCESS){status=RegSetValueEx(key,L"interfaceLanguage",0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),DWORD((value.size()+1)*sizeof(wchar_t)));RegCloseKey(key);}
  if(status!=ERROR_SUCCESS){SendDlgItemMessage(settings,LANGUAGE,CB_SETCURSEL,localization::language()==localization::Language::english?1:0,0);error(tr(L"无法保存界面语言设置，请重试。",L"Could not save the interface language. Please try again."));return;}
  localization::setLanguage(next);settingsLabels.refresh();
  SetWindowText(settings,tr(L"Snapliq 设置",L"Snapliq Settings"));
  if(ocrWindow){SetWindowText(ocrWindow,tr(L"提取文字 · Snapliq",L"Extract text · Snapliq"));SetDlgItemText(ocrWindow,1,tr(L"复制文本",L"Copy text"));SetDlgItemText(ocrWindow,OCR_VAULT,tr(L"保存至 Prompt Vault Pro",L"Save to Prompt Vault Pro"));setOCRPlaceholder(ocrPlaceholder);refreshOCRActions();}
  if(recordingWindow)recordingWindow->refreshLanguage();
  if(overlay)InvalidateRect(overlay,nullptr,FALSE);
  if(recordingSessionPending)SendMessage(host,WM_TIMER,2,0);
 }
 void runOCR(OCRRequest request){
  // A newer selection replaces the queued request without blocking the UI or
  // starting an unbounded set of recognizers. The active request owns its pixels.
  if(ocrBusy){pendingOCR=std::make_unique<OCRRequest>(std::move(request));return;}
  if(ocrWorker.joinable())ocrWorker.join();
  ocrBusy=true;
  try{ocrWorker=std::thread([this,request=std::move(request)]{
   auto result=new OCRResult;result->generation=request.generation;bool initialized=false;
   try{winrt::init_apartment(winrt::apartment_type::multi_threaded);initialized=true;result->text=recognizeText(request.image);}
   catch(const winrt::hresult_error& e){result->error=e.message().c_str();}
   catch(const std::exception& e){std::string t=e.what();result->error.assign(t.begin(),t.end());}
   if(initialized)winrt::uninit_apartment();
   if(!PostMessage(host,OCR_DONE,0,reinterpret_cast<LPARAM>(result)))delete result;
  });}catch(const std::exception&){ocrBusy=false;setOCRPlaceholder(OCRPlaceholder::startFailed);}
 }
 void completeOCR(std::unique_ptr<OCRResult> result){
  ocrBusy=false;
  if(ocrEdit&&result->generation==ocrGeneration&&ocrPlaceholder==OCRPlaceholder::loading){
   updatingOCRText=true;
   ocrPlaceholder=result->error.empty()?OCRPlaceholder::none:OCRPlaceholder::recognitionError;
   SetWindowText(ocrEdit,result->error.empty()?result->text.c_str():result->error.c_str());
   updatingOCRText=false;refreshOCRActions();
  }
  if(pendingOCR){auto next=std::move(pendingOCR);if(ocrEdit&&next->generation==ocrGeneration)runOCR(std::move(*next));}
 }
 void extract(){
  if(!canExport())return;
  try{
   auto image=current();
   if(!ocrWindow){
    ocrWindow=CreateWindowEx(WS_EX_TOOLWINDOW,L"SnapliqOCR",tr(L"提取文字 · Snapliq",L"Extract text · Snapliq"),WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,620,430,host,nullptr,GetModuleHandle(nullptr),nullptr);
    if(!ocrWindow)winrt::throw_last_error();
    ocrEdit=CreateWindowEx(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_VSCROLL|WS_TABSTOP|ES_WANTRETURN|ES_MULTILINE|ES_AUTOVSCROLL,15,15,570,300,ocrWindow,nullptr,GetModuleHandle(nullptr),nullptr);
    if(!ocrEdit){auto code=GetLastError();DestroyWindow(ocrWindow);ocrWindow=nullptr;winrt::throw_hresult(HRESULT_FROM_WIN32(code));}
    addOCRControls();
    SendMessage(ocrEdit,EM_SETLIMITTEXT,1000000,0);applyWindowDpi(ocrWindow);
   }
   const auto token=++ocrGeneration;
   vaultResult=VaultResult::idle;lastVaultText.clear();
   setOCRPlaceholder(OCRPlaceholder::loading);
   // OCR keeps the cropped image; the capture session must be gone, not hidden.
   closeCapture();ShowWindow(ocrWindow,IsIconic(ocrWindow)?SW_RESTORE:SW_SHOW);SetForegroundWindow(ocrWindow);
   runOCR({token,std::move(image)});
  }catch(const winrt::hresult_error& e){error(e.message().c_str());}
  catch(const std::exception& e){std::string t=e.what();error(std::wstring(t.begin(),t.end()));}
 }
 void startRecording(RecordingOptions options){
  if(recordingSessionPending||recorder.active())return;
  try{
   if(options.path.empty())options.path=recording_preferences::automaticPath(folder);
   if(settings)ShowWindow(settings,SW_HIDE);closeCapture();
   if(recordingWindow)recordingWindow->hidePicker();
   ShowWindow(orb,SW_HIDE);
   DwmFlush();recordingSessionPending=true;
   recorder.start(options,[this](RecordingOutcome result){auto value=new RecordingOutcome(std::move(result));if(!PostMessage(host,RECORD_DONE,0,reinterpret_cast<LPARAM>(value)))delete value;});
   SetTimer(host,2,250,nullptr);refreshOrb();if(recordingWindow)recordingWindow->update();
  }catch(const winrt::hresult_error& e){recordingSessionPending=false;refreshOrb();error(e.message().c_str());}
  catch(const std::exception& e){recordingSessionPending=false;refreshOrb();std::string t=e.what();error(std::wstring(t.begin(),t.end()));}
 }
 void ensureRecordingWindow(){if(!recordingWindow)recordingWindow=std::make_unique<RecordingWindow>(recorder,host,[this](RecordingOptions o){startRecording(o);});}
 void quickRecording(){
  // Never turn a rapid repeat during setup/finalization into a second recording.
  if(recordingSessionPending){if(recorder.active()&&recorder.started()&&!recorder.stopping()){recorder.stop();if(recordingWindow)recordingWindow->update();}return;}
  if(busy||quitAfterRecord||saveStage!=SaveStage::idle)return;
  POINT point;GetCursorPos(&point);RecordingOptions options;options.monitor=MonitorFromPoint(point,MONITOR_DEFAULTTOPRIMARY);
  options.systemAudio=recording_preferences::enabled(recording_preferences::systemAudioKey);options.microphone=recording_preferences::enabled(recording_preferences::microphoneKey);
  ensureRecordingWindow();startRecording(options);
 }
 void showSettings();
 void command(int action){
  switch(action){
   case REGION:capture(false);break;case SCREEN:capture(true);break;case WINDOW:capture(false,true);break;
   case OCR:extract();break;
   case CONNECT_CHROME:try{NativeBridge::registerHost();report(tr(L"已为此应用注册 Chrome 连接。",L"Chrome connection registered for this application."));}catch(const winrt::hresult_error& e){error(e.message().c_str());}catch(const std::exception& e){std::string t=e.what();error(std::wstring(t.begin(),t.end()));}break;
   case SMART_NAMES:writeInt(L"smartScreenshotNames",IsDlgButtonChecked(settings,SMART_NAMES)==BST_CHECKED);break;
   case SMART:writeInt(L"smart",IsDlgButtonChecked(settings,SMART)==BST_CHECKED);break;
   case CONTROLS:writeInt(L"controls",IsDlgButtonChecked(settings,CONTROLS)==BST_CHECKED);break;
   case ORB_SNAP:orbSnapToEdge=IsDlgButtonChecked(settings,ORB_SNAP)==BST_CHECKED;writeInt(L"orbSnapToEdge",orbSnapToEdge);if(orbSnapToEdge&&!orbPositionLocked)adjustOrb(false);break;
   case ORB_LOCK:orbPositionLocked=IsDlgButtonChecked(settings,ORB_LOCK)==BST_CHECKED;writeInt(L"orbPositionLocked",orbPositionLocked);break;
   case ORB_TOGGLE_LOCK:orbPositionLocked=!orbPositionLocked;writeInt(L"orbPositionLocked",orbPositionLocked);if(settings)CheckDlgButton(settings,ORB_LOCK,orbPositionLocked?BST_CHECKED:BST_UNCHECKED);break;
   case RECORD:ensureRecordingWindow();recordingWindow->present();break;
   case QUICK_RECORD:quickRecording();break;
   case PAUSE_RECORD:recorder.pause();if(recordingWindow)recordingWindow->update();break;
   case STOP_RECORD:recorder.stop();break;
   case RESTORE:writeInt(L"orbHidden",0);writeInt(L"orbDate",0);refreshOrb();break;
   case TODAY:writeInt(L"orbDate",dateKey());refreshOrb();break;case HIDE:writeInt(L"orbHidden",1);refreshOrb();break;
   case SETTINGS:showSettings();break;case QUIT:closeCapture();if(recorder.active()){quitAfterRecord=true;recorder.stop();report(tr(L"正在停止并保存录屏…",L"Stopping and saving the recording…"));}else DestroyWindow(host);break;
   case COPY:copied();break;case SAVE:save(false);break;case SAVEAS:save(true);break;
   case FOLDER:{auto path=choosePath(true);if(!path.empty()){folder=path;writeString(L"folder",folder);}break;}
   case APPLYKEY:applyShortcut(false);break;
   case APPLY_RECORD_KEY:applyShortcut(true);break;
   case STARTUP:{
    HKEY key;auto enabled=IsDlgButtonChecked(settings,STARTUP)==BST_CHECKED;
    if(RegCreateKeyEx(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS){
     LSTATUS result;if(enabled){wchar_t path[32768];GetModuleFileName(nullptr,path,32768);auto quoted=L"\""+std::wstring(path)+L"\"";result=RegSetValueEx(key,L"SnapliqDevelopment",0,REG_SZ,reinterpret_cast<const BYTE*>(quoted.c_str()),DWORD((quoted.size()+1)*2));}
     else result=RegDeleteValue(key,L"SnapliqDevelopment");RegCloseKey(key);if(result!=ERROR_SUCCESS&&result!=ERROR_FILE_NOT_FOUND)error(tr(L"无法更新开机启动设置。",L"Could not update startup setting."));
    }break;
   }
  }
 }
} app;
LRESULT CALLBACK HostProc(HWND w,UINT m,WPARAM a,LPARAM b){
 switch(m){
 case WM_HOTKEY:if(a==1)app.capture(false);else if(a==2)app.quickRecording();return 0;
 case WM_COMMAND:app.command(LOWORD(a));return 0;
 case TRAY:if(b==WM_LBUTTONUP)app.capture(false);else if(b==WM_RBUTTONUP)app.popup(false);return 0;
 case CAPTURED:app.showCapture(reinterpret_cast<Result*>(b));return 0;
 case SAVE_READY:app.completeSave(std::unique_ptr<SaveJob>(reinterpret_cast<SaveJob*>(b)));return 0;
 case VAULT_DONE:app.finishVaultSave(static_cast<unsigned>(a),static_cast<App::VaultResult>(b));return 0;
 case OCR_DONE:app.completeOCR(std::unique_ptr<OCRResult>(reinterpret_cast<OCRResult*>(b)));return 0;
 case HIT_DONE:{std::unique_ptr<HitResult> r(reinterpret_cast<HitResult*>(b));app.hitBusy=false;POINT p;GetCursorPos(&p);if(app.desktop&&app.overlay&&!app.selected&&!app.dragging&&r->generation==app.generation&&std::abs(p.x-r->point.x)+std::abs(p.y-r->point.y)<5&&r->rect.right>r->rect.left){app.candidate={double(r->rect.left-app.desktop->bounds.left),double(r->rect.top-app.desktop->bounds.top),double(r->rect.right-r->rect.left),double(r->rect.bottom-r->rect.top)};app.candidateValid=true;InvalidateRect(app.overlay,nullptr,FALSE);}return 0;}
 case RECORD_DONE:{app.recordingSessionPending=false;app.tray.uFlags=NIF_TIP;wcscpy_s(app.tray.szTip,PRODUCT_NAME);Shell_NotifyIcon(NIM_MODIFY,&app.tray);std::unique_ptr<RecordingOutcome> r(reinterpret_cast<RecordingOutcome*>(b));KillTimer(w,2);if(app.recordingWindow)app.recordingWindow->update();app.refreshOrb();app.report(r->saved?tr(L"已保存录屏\n",L"Recording saved\n")+r->path:tr(L"录屏未完成",L"Recording did not finish"));if(!r->message.empty()&&!app.quitAfterRecord)app.error(r->message);if(app.quitAfterRecord)DestroyWindow(w);return 0;}
 case WM_TIMER:if(a==2){if(app.recordingWindow)app.recordingWindow->update();app.tray.uFlags=NIF_TIP;wcsncpy_s(app.tray.szTip,app.recorder.stopping()?tr(L"Snapliq - 正在保存",L"Snapliq - Finishing"):!app.recorder.started()?tr(L"Snapliq - 准备中",L"Snapliq - Preparing"):app.recorder.paused()?tr(L"Snapliq - 已暂停",L"Snapliq - Paused"):tr(L"Snapliq - 录制中",L"Snapliq - Recording"),_TRUNCATE);Shell_NotifyIcon(NIM_MODIFY,&app.tray);}else app.refreshOrb();return 0;
 case WM_DISPLAYCHANGE:app.recorder.stop();app.closeCapture();app.placeOrb();if(app.settings)app.fitSettings();return 0;
 case WM_TIMECHANGE:app.refreshOrb();return 0;
 case WM_SETTINGCHANGE:app.refreshTrayIcon();if(a==SPI_SETWORKAREA){app.placeOrb();if(app.settings)app.fitSettings();}return 0;
 case WM_POWERBROADCAST:if(a==PBT_APMSUSPEND){app.recorder.stop();app.closeCapture();}else if(a==PBT_APMRESUMEAUTOMATIC){app.placeOrb();app.refreshOrb();if(app.settings)app.fitSettings();}return TRUE;
 case WM_DESTROY:app.bridge.stop();UnregisterHotKey(w,1);UnregisterHotKey(w,2);Shell_NotifyIcon(NIM_DELETE,&app.tray);app.recorder.stop();app.recorder.join();if(app.recordingWindow)app.recordingWindow->close();if(app.worker.joinable())app.worker.join();if(app.saveWorker.joinable())app.saveWorker.join();if(app.ocrWorker.joinable())app.ocrWorker.join();if(app.vaultWorker.joinable())app.vaultWorker.join();if(app.hitWorker.joinable())app.hitWorker.join();PostQuitMessage(0);return 0;
 }return DefWindowProc(w,m,a,b);
}
LRESULT CALLBACK OrbProc(HWND w,UINT m,WPARAM a,LPARAM b){
 switch(m){
 case WM_PAINT:{
  PAINTSTRUCT ps;auto dc=BeginPaint(w,&ps);RECT r;GetClientRect(w,&r);auto brush=CreateSolidBrush(RGB(34,35,38));FillRect(dc,&r,brush);DeleteObject(brush);
  SetMapMode(dc,MM_ANISOTROPIC);SetWindowExtEx(dc,48,48,nullptr);SetViewportExtEx(dc,r.right,r.bottom,nullptr);
  auto pen=CreatePen(PS_SOLID,3,RGB(238,240,242));auto old=SelectObject(dc,pen);
  MoveToEx(dc,14,26,nullptr);LineTo(dc,14,14);LineTo(dc,26,14);MoveToEx(dc,22,34,nullptr);LineTo(dc,34,34);LineTo(dc,34,22);
  auto oldBrush=SelectObject(dc,GetStockObject(WHITE_BRUSH));Ellipse(dc,22,22,27,27);SelectObject(dc,oldBrush);SelectObject(dc,old);DeleteObject(pen);EndPaint(w,&ps);return 0;
 }
 case WM_LBUTTONDOWN:app.orbDragging=false;GetCursorPos(&app.orbStart);GetWindowRect(w,&app.orbOrigin);SetCapture(w);return 0;
 case WM_MOUSEMOVE:if(GetCapture()==w){
  POINT p;GetCursorPos(&p);int dx=p.x-app.orbStart.x,dy=p.y-app.orbStart.y;
  // A locked drag attempt is consumed, so releasing cannot take a screenshot.
  if(std::abs(dx)+std::abs(dy)>dip(w,4))app.orbDragging=true;
  if(app.orbDragging&&!app.orbPositionLocked)app.positionOrb(app.orbOrigin.left+dx,app.orbOrigin.top+dy,MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),false,false);
 }return 0;
 case WM_LBUTTONUP:{
  if(GetCapture()!=w)return 0;POINT p;GetCursorPos(&p);
  const bool dragged=app.orbDragging||std::abs(p.x-app.orbStart.x)+std::abs(p.y-app.orbStart.y)>dip(w,4);ReleaseCapture();
  if(dragged){if(!app.orbPositionLocked)app.adjustOrb(false);}else app.capture(false);return 0;
 }
 case WM_CAPTURECHANGED:app.orbDragging=false;return 0;
 case WM_RBUTTONUP:app.popup(true);return 0;
 case WM_DPICHANGED:{
  if(app.orbLayoutInProgress||!app.orb)return 0;auto r=reinterpret_cast<RECT*>(b);POINT center{(r->left+r->right)/2,(r->top+r->bottom)/2};
  const bool persist=GetCapture()!=w;
  const bool restoreDock=persist&&app.orbSnapToEdge&&!app.orbPositionLocked&&readInt(L"orbWasDocked",0)!=0;
  // A DPI decrease shrinks the orb. Keep its saved edge instead of persisting
  // the old top-left as a new free position, unless locked or actively dragged.
  app.positionOrb(r->left,r->top,MonitorFromPoint(center,MONITOR_DEFAULTTONEAREST),restoreDock,persist,int(readInt(L"orbDockedEdge",DWORD(-1))));return 0;
 }
 }return DefWindowProc(w,m,a,b);
}
LRESULT CALLBACK OverlayProc(HWND w,UINT m,WPARAM a,LPARAM b){
 switch(m){
 case WM_ERASEBKGND:return 1;
 case WM_PAINT:{PAINTSTRUCT ps;auto dc=BeginPaint(w,&ps);auto memory=CreateCompatibleDC(dc);RECT r;GetClientRect(w,&r);auto bitmap=CreateCompatibleBitmap(dc,r.right,r.bottom);auto old=SelectObject(memory,bitmap);app.paint(memory);BitBlt(dc,0,0,r.right,r.bottom,memory,0,0,SRCCOPY);SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);EndPaint(w,&ps);return 0;}
 case WM_LBUTTONDOWN:app.down({GET_X_LPARAM(b),GET_Y_LPARAM(b)});return 0;
 case WM_MOUSEMOVE:app.move({GET_X_LPARAM(b),GET_Y_LPARAM(b)});return 0;
 case WM_LBUTTONUP:
  if(app.dragging){
   if(!app.selected&&app.candidateValid&&sl_contains(app.candidate,{double(GET_X_LPARAM(b)),double(GET_Y_LPARAM(b))})){app.selection=app.candidate;app.selected=true;}
   app.dragging=false;app.barsHidden=false;ReleaseCapture();InvalidateRect(w,nullptr,FALSE);
  }return 0;
 case WM_KEYDOWN:
  if(a==VK_ESCAPE){if(app.saveStage!=SaveStage::writing)app.closeCapture();return 0;}
  if(app.saveStage!=SaveStage::idle||app.dragging)return 0;
  if(a=='H'){app.barsHidden=!app.barsHidden;InvalidateRect(w,nullptr,FALSE);return 0;}
  if(a==VK_RETURN||(a=='C'&&(GetKeyState(VK_CONTROL)&0x8000)))app.copied();else if(a=='S'&&(GetKeyState(VK_CONTROL)&0x8000))app.save((GetKeyState(VK_SHIFT)&0x8000)!=0);
  else if(app.selected&&a>=VK_LEFT&&a<=VK_DOWN){double step=(GetKeyState(VK_SHIFT)&0x8000)?10:1;bool size=GetKeyState(VK_MENU)&0x8000;
   if(a==VK_LEFT){if(size)app.selection.width=std::max(1.0,app.selection.width-step);else app.selection.x-=step;}
   if(a==VK_RIGHT){if(size)app.selection.width+=step;else app.selection.x+=step;}
   if(a==VK_UP){if(size)app.selection.height=std::max(1.0,app.selection.height-step);else app.selection.y-=step;}
   if(a==VK_DOWN){if(size)app.selection.height+=step;else app.selection.y+=step;}
   app.selection=sl_clamp(app.selection,{0,0,double(app.desktop->image.width),double(app.desktop->image.height)});InvalidateRect(w,nullptr,FALSE);
  }return 0;
 case WM_CLOSE:app.closeCapture();return 0;
 }return DefWindowProc(w,m,a,b);
}
LRESULT CALLBACK OCRProc(HWND w,UINT m,WPARAM a,LPARAM b){
 if(m==WM_GETMINMAXINFO){
  auto info=reinterpret_cast<MINMAXINFO*>(b);
  info->ptMinTrackSize={dip(w,390),dip(w,240)};return 0;
 }
 if(m==WM_DPICHANGED){applyWindowDpi(w,HIWORD(a),reinterpret_cast<RECT*>(b));return 0;}
 if(m==WM_NCDESTROY)releaseDpiFont(w);
 if(m==WM_COMMAND&&HIWORD(a)==EN_CHANGE&&reinterpret_cast<HWND>(b)==app.ocrEdit&&!app.updatingOCRText){
  app.ocrPlaceholder=App::OCRPlaceholder::none;
  if(!app.vaultBusy)app.vaultResult=!app.lastVaultText.empty()&&app.currentOCRText()==app.lastVaultText?App::VaultResult::saved:App::VaultResult::idle;
  app.refreshOCRActions();
  return 0;
 }
 if(m==WM_COMMAND&&LOWORD(a)==OCR_VAULT&&HIWORD(a)==BN_CLICKED){app.savePrompt();return 0;}
 if(m==WM_COMMAND&&LOWORD(a)==1&&app.ocrEdit){
  if(!app.currentOCRText().empty()){SendMessage(app.ocrEdit,EM_SETSEL,0,-1);SendMessage(app.ocrEdit,WM_COPY,0,0);}
  return 0;
 }
 if(m==WM_SIZE&&a!=SIZE_MINIMIZED&&app.ocrEdit){app.layoutOCR(LOWORD(b),HIWORD(b));return 0;}
 if(m==WM_CLOSE||(m==WM_COMMAND&&LOWORD(a)==IDCANCEL)){
  ++app.ocrGeneration;app.pendingOCR.reset();app.lastVaultText.clear();app.vaultResult=App::VaultResult::idle;
  DestroyWindow(w);app.ocrWindow=app.ocrEdit=nullptr;return 0;
 }
 return DefWindowProc(w,m,a,b);
}
LRESULT CALLBACK SettingsProc(HWND w,UINT m,WPARAM a,LPARAM b){
 if(m==WM_DPICHANGED){
  auto old=UINT(reinterpret_cast<UINT_PTR>(GetProp(w,L"Snapliq.Dpi")));if(!old)old=96;
  app.settingsDpiChanging=true;app.settingsScrollOffset=MulDiv(app.settingsScrollOffset,HIWORD(a),old);applyWindowDpi(w,HIWORD(a),reinterpret_cast<RECT*>(b));app.settingsDpiChanging=false;app.fitSettings();return 0;
 }
 if(m==WM_NCDESTROY)releaseDpiFont(w);
 if(m==WM_SIZE){app.updateSettingsScroll();return 0;}
 if(m==WM_HSCROLL&&reinterpret_cast<HWND>(b)==GetDlgItem(w,ORB_SIZE)){app.setOrbSize();return 0;}
 if(m==WM_VSCROLL){
  SCROLLINFO info{sizeof(info),SIF_ALL};GetScrollInfo(w,SB_VERT,&info);int next=app.settingsScrollOffset;
  switch(LOWORD(a)){case SB_LINEUP:next-=dip(w,24);break;case SB_LINEDOWN:next+=dip(w,24);break;case SB_PAGEUP:next-=int(info.nPage);break;case SB_PAGEDOWN:next+=int(info.nPage);break;case SB_THUMBTRACK:case SB_THUMBPOSITION:next=info.nTrackPos;break;case SB_TOP:next=0;break;case SB_BOTTOM:next=info.nMax;break;}
  app.scrollSettings(next);return 0;
 }
 if(m==WM_MOUSEWHEEL){app.scrollSettings(app.settingsScrollOffset-GET_WHEEL_DELTA_WPARAM(a)*dip(w,48)/WHEEL_DELTA);return 0;}
 if(m==WM_COMMAND){if(LOWORD(a)==LANGUAGE){if(HIWORD(a)==CBN_SELCHANGE)app.changeLanguage();}else app.command(LOWORD(a));return 0;}
 if(m==WM_CLOSE){ShowWindow(w,SW_HIDE);return 0;}return DefWindowProc(w,m,a,b);
}
void App::showSettings(){
 if(settings){fitSettings();ShowWindow(settings,SW_SHOW);SetForegroundWindow(settings);return;}
 settings=CreateWindowEx(WS_EX_APPWINDOW,L"SnapliqSettings",tr(L"Snapliq 设置",L"Snapliq Settings"),WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_VSCROLL,CW_USEDEFAULT,CW_USEDEFAULT,690,690,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
 auto child=[&](const wchar_t* cls,const wchar_t* title,DWORD style,int x,int y,int width,int height,int id){return CreateWindowEx(0,cls,title,WS_CHILD|WS_VISIBLE|style,x,y,width,height,settings,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);};
 auto label=[&](const wchar_t* cls,const wchar_t* zh,const wchar_t* en,DWORD style,int x,int y,int width,int height,int id){auto w=child(cls,tr(zh,en),style,x,y,width,height,id);settingsLabels.add(w,zh,en);return w;};
 child(L"STATIC",PRODUCT_NAME,0,24,22,600,28,0);
 label(L"STATIC",L"Capture. Record. Share. · 独立桌面截图与录屏",L"Capture. Record. Share. · Desktop screenshots and recording",0,24,54,630,25,0);
 child(L"STATIC",L"语言 / Language",0,24,98,200,25,0);
 auto language=child(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,235,93,230,150,LANGUAGE);
 SendMessage(language,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"简体中文"));SendMessage(language,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"English"));
 SendMessage(language,CB_SETCURSEL,localization::language()==localization::Language::english?1:0,0);
 label(L"STATIC",L"全局截图快捷键",L"Screenshot shortcut",0,24,152,200,25,0);
 hotkeyControl=child(HOTKEY_CLASS,L"",WS_BORDER|WS_TABSTOP,235,148,180,28,0);
 BYTE flags=((mods&MOD_CONTROL)?HOTKEYF_CONTROL:0)|((mods&MOD_ALT)?HOTKEYF_ALT:0)|((mods&MOD_SHIFT)?HOTKEYF_SHIFT:0);SendMessage(hotkeyControl,HKM_SETHOTKEY,MAKEWORD(vk,flags),0);
 label(L"BUTTON",L"应用",L"Apply",BS_PUSHBUTTON|WS_TABSTOP,440,148,95,28,APPLYKEY);
 label(L"STATIC",L"快速录屏快捷键",L"Quick recording shortcut",0,24,197,200,25,0);
 recordHotkeyControl=child(HOTKEY_CLASS,L"",WS_BORDER|WS_TABSTOP,235,193,180,28,0);
 BYTE recordFlags=((recordMods&MOD_CONTROL)?HOTKEYF_CONTROL:0)|((recordMods&MOD_ALT)?HOTKEYF_ALT:0)|((recordMods&MOD_SHIFT)?HOTKEYF_SHIFT:0);SendMessage(recordHotkeyControl,HKM_SETHOTKEY,MAKEWORD(recordVK,recordFlags),0);
 label(L"BUTTON",L"应用",L"Apply",BS_PUSHBUTTON|WS_TABSTOP,440,193,95,28,APPLY_RECORD_KEY);
 label(L"STATIC",L"录制鼠标所在屏幕；再次按下停止并自动保存。",L"Records the screen under your pointer. Press again to stop and save.",0,24,230,630,25,0);
 label(L"BUTTON",L"默认保存位置…",L"Default save folder…",BS_PUSHBUTTON|WS_TABSTOP,24,276,240,32,FOLDER);
 label(L"BUTTON",L"显示悬浮球",L"Show floating orb",BS_PUSHBUTTON|WS_TABSTOP,285,276,250,32,RESTORE);
 label(L"STATIC",L"未设置录屏目录时使用：视频 / Snapliq",L"Recordings use Videos / Snapliq until you choose a folder.",0,24,315,630,25,0);
 label(L"BUTTON",L"吸附屏幕边缘",L"Snap to screen edges",BS_AUTOCHECKBOX|WS_TABSTOP,24,350,250,28,ORB_SNAP);CheckDlgButton(settings,ORB_SNAP,orbSnapToEdge?BST_CHECKED:BST_UNCHECKED);
 label(L"BUTTON",L"锁定当前位置",L"Lock current position",BS_AUTOCHECKBOX|WS_TABSTOP,315,350,300,28,ORB_LOCK);CheckDlgButton(settings,ORB_LOCK,orbPositionLocked?BST_CHECKED:BST_UNCHECKED);
 label(L"STATIC",L"悬浮球大小",L"Floating orb size",0,24,393,160,26,0);
 auto slider=label(TRACKBAR_CLASS,L"悬浮球大小",L"Floating orb size",TBS_HORZ|TBS_NOTICKS|WS_TABSTOP,190,384,300,34,ORB_SIZE);
 SendMessage(slider,TBM_SETRANGE,TRUE,MAKELPARAM(32,96));SendMessage(slider,TBM_SETLINESIZE,0,1);SendMessage(slider,TBM_SETPAGESIZE,0,8);SendMessage(slider,TBM_SETPOS,TRUE,orbDiameter);
 auto sizeLabel=std::to_wstring(orbDiameter)+L" DIP";child(L"STATIC",sizeLabel.c_str(),0,510,393,100,26,ORB_SIZE_LABEL);
 label(L"BUTTON",L"登录时启动 Snapliq",L"Start Snapliq when I sign in",BS_AUTOCHECKBOX|WS_TABSTOP,24,430,600,28,STARTUP);
 DWORD bytes=0;bool enabled=RegGetValue(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",L"SnapliqDevelopment",RRF_RT_REG_SZ,nullptr,nullptr,&bytes)==ERROR_SUCCESS;CheckDlgButton(settings,STARTUP,enabled?BST_CHECKED:BST_UNCHECKED);
 label(L"BUTTON",L"开始截图",L"Take screenshot",BS_DEFPUSHBUTTON|WS_TABSTOP,24,472,240,34,REGION);
 label(L"BUTTON",L"屏幕录制…",L"Screen recording…",BS_PUSHBUTTON|WS_TABSTOP,285,472,250,34,RECORD);
 label(L"BUTTON",L"智能框选窗口",L"Detect window boundaries",BS_AUTOCHECKBOX|WS_TABSTOP,24,516,270,28,SMART);CheckDlgButton(settings,SMART,readInt(L"smart",0)?BST_CHECKED:BST_UNCHECKED);
 label(L"BUTTON",L"识别窗口内控件",L"Detect controls inside windows",BS_AUTOCHECKBOX|WS_TABSTOP,315,516,320,28,CONTROLS);CheckDlgButton(settings,CONTROLS,readInt(L"controls",0)?BST_CHECKED:BST_UNCHECKED);
 label(L"BUTTON",L"连接 Snapliq for Chrome",L"Connect Snapliq for Chrome",BS_PUSHBUTTON|WS_TABSTOP,24,556,350,28,CONNECT_CHROME);
 label(L"BUTTON",L"按画面内容自动命名截图（仅在本机识别）",L"Name screenshots from their content on this PC",BS_AUTOCHECKBOX|WS_TABSTOP,24,598,625,28,SMART_NAMES);
 CheckDlgButton(settings,SMART_NAMES,readInt(L"smartScreenshotNames",1)?BST_CHECKED:BST_UNCHECKED);
 label(L"STATIC",L"关闭设置后，系统托盘和两组快捷键继续运行。",L"Closing settings keeps the system tray and both shortcuts active.",0,24,640,630,24,0);
 SendMessage(settings,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(LoadIcon(GetModuleHandle(nullptr),MAKEINTRESOURCE(1))));
 applyWindowDpi(settings);fitSettings();ShowWindow(settings,SW_SHOW);SetForegroundWindow(settings);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
 localization::setLanguage(localization::fromPreference(readString(L"interfaceLanguage")));
 if(!supportedWindowsHost()){
  MessageBoxW(nullptr,tr(L"Snapliq 需要 Windows 10 2004（版本号 19041）或更新版本，也支持 Windows 11。\n请更新 Windows 后再启动。",L"Snapliq requires Windows 10 version 2004 (build 19041) or later, including Windows 11.\nUpdate Windows before launching Snapliq."),tr(L"Snapliq · 系统版本不支持",L"Snapliq · Unsupported Windows version"),MB_OK|MB_ICONWARNING);
  return 1;
 }
 int argc=0;auto argv=CommandLineToArgvW(GetCommandLine(),&argc);
 if(argv&&argc>1&&std::wstring(argv[1]).starts_with(L"chrome-extension://")){auto origin=std::wstring(argv[1]);LocalFree(argv);return NativeBridge::runHost(origin.c_str());}
 if(argv)LocalFree(argv);
 HANDLE single=CreateMutex(nullptr,FALSE,L"Local\\Snapliq.Development");if(GetLastError()==ERROR_ALREADY_EXISTS){if(single)CloseHandle(single);return 0;}
 winrt::init_apartment(winrt::apartment_type::single_threaded);INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES};InitCommonControlsEx(&controls);
 for(auto entry:std::vector<std::pair<const wchar_t*,WNDPROC>>{{L"SnapliqHost",HostProc},{L"SnapliqOrb",OrbProc},{L"SnapliqOverlay",OverlayProc},{L"SnapliqSettings",SettingsProc},{L"SnapliqOCR",OCRProc}}){
  WNDCLASS cls{};cls.hInstance=instance;cls.lpszClassName=entry.first;cls.lpfnWndProc=entry.second;cls.hCursor=LoadCursor(nullptr,IDC_CROSS);cls.hIcon=LoadIcon(instance,MAKEINTRESOURCE(1));cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);RegisterClass(&cls);
 }
 app.host=CreateWindowEx(WS_EX_TOOLWINDOW,L"SnapliqHost",PRODUCT_NAME,WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
 app.orb=CreateWindowEx(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"SnapliqOrb",PRODUCT_NAME,WS_POPUP,0,0,48,48,app.host,nullptr,instance,nullptr);SetWindowDisplayAffinity(app.orb,WDA_EXCLUDEFROMCAPTURE);
 app.placeOrb(hasInt(L"orbX")&&hasInt(L"orbY"));app.refreshOrb();
 app.tray.cbSize=sizeof(app.tray);app.tray.hWnd=app.host;app.tray.uID=1;app.tray.uCallbackMessage=TRAY;app.tray.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;app.tray.hIcon=LoadIcon(instance,MAKEINTRESOURCE(2));wcscpy_s(app.tray.szTip,PRODUCT_NAME);Shell_NotifyIcon(NIM_ADD,&app.tray);
 app.bridge.start([](int action){PostMessage(app.host,WM_COMMAND,action,0);});
 app.refreshTrayIcon();app.registerKey();app.registerRecordingKey();SetTimer(app.host,1,60000,nullptr);app.showSettings();
 MSG message;while(GetMessage(&message,nullptr,0,0)>0){
  if(app.ocrWindow&&IsWindowVisible(app.ocrWindow)&&IsDialogMessage(app.ocrWindow,&message))continue;
  if(app.settings&&IsWindowVisible(app.settings)&&IsDialogMessage(app.settings,&message))continue;
  if(app.recordingWindow&&app.recordingWindow->handleDialogMessage(&message))continue;
  TranslateMessage(&message);DispatchMessage(&message);
 }
 if(single)CloseHandle(single);return 0;
}
