// Exercise the production settings/OCR language-change path with real Win32
// controls. This does not capture a screen, record audio, or register shortcuts.
#include "main.cpp"
#include <iostream>
#include <array>
#include <cstring>
#include <stdexcept>

namespace {
unsigned checks=0;
void expect(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
std::wstring windowText(HWND window){
 std::wstring value(size_t(GetWindowTextLengthW(window))+1,L'\0');
 value.resize(size_t(GetWindowTextW(window,value.data(),int(value.size()))));return value;
}
void chooseLanguage(int index){
 SendDlgItemMessageW(app.settings,LANGUAGE,CB_SETCURSEL,index,0);
 SendMessageW(app.settings,WM_COMMAND,MAKEWPARAM(LANGUAGE,CBN_SELCHANGE),reinterpret_cast<LPARAM>(GetDlgItem(app.settings,LANGUAGE)));
}
void vaultChecks(){
 using V=prompt_vault::Result;
 auto save=GetDlgItem(app.ocrWindow,OCR_VAULT);
 auto copy=GetDlgItem(app.ocrWindow,1);
 auto label=GetDlgItem(app.ocrWindow,OCR_STATUS);
 expect(save&&copy&&label,"Missing OCR actions");
 expect(windowText(save)==L"保存至 Prompt Vault Pro","Initial localized save title");
 expect(!IsWindowEnabled(save)&&!IsWindowEnabled(copy),"Empty OCR must not be submitted");
 app.setOCRPlaceholder(App::OCRPlaceholder::loading);
 expect(!IsWindowEnabled(save)&&app.currentOCRText().empty(),"Never save OCR placeholder text");
 app.ocrPlaceholder=App::OCRPlaceholder::none;
 const std::wstring source=L"中文编辑\r\n  English and emoji \U0001F3AC";
 SetWindowTextW(app.ocrEdit,source.c_str());app.refreshOCRActions();
 expect(IsWindowEnabled(save)&&app.currentOCRText()==source,"Use the edited body with line breaks");
 for(int width:{370,620,1000}){
  app.layoutOCR(dip(app.ocrWindow,width),dip(app.ocrWindow,320));
  RECT a{},b{},c{},d{};
  GetWindowRect(save,&a);GetWindowRect(copy,&b);GetWindowRect(label,&c);GetWindowRect(app.ocrEdit,&d);
  expect(a.left>=d.left&&a.right<b.left&&a.top==b.top&&b.right<=d.right,"Save and copy must remain adjacent");
  expect(c.bottom<=a.top||c.right<=a.left,"Status overlaps save");
  expect(d.bottom<c.top&&d.bottom<a.top,"Actions overlap text");
 }
 app.vaultBusy=true;app.vaultResult=V::saving;app.submittedPrompt=source;app.refreshOCRActions();
 expect(!IsWindowEnabled(save)&&IsWindowEnabled(copy),"Save must be single-flight");
 app.finishVaultSave(app.ocrGeneration,V::saved);
 expect(!IsWindowEnabled(save)&&windowText(label)==L"已存入「快速提示词」","Missing success state");
 app.submittedPrompt=source;app.vaultBusy=true;
 SetWindowTextW(app.ocrEdit,L"新的编辑");app.finishVaultSave(app.ocrGeneration,V::saved);
 expect(IsWindowEnabled(save)&&windowText(label).empty(),"Late save overwrote new editor status");
 app.submittedPrompt=app.currentOCRText();app.finishVaultSave(app.ocrGeneration,V::failed);
 expect(IsWindowEnabled(save)&&app.currentOCRText()==L"新的编辑","Retry must preserve edits");
 app.submittedPrompt=app.currentOCRText();app.finishVaultSave(app.ocrGeneration,V::duplicate);
 expect(!IsWindowEnabled(save)&&windowText(label)==L"「快速提示词」中已存在","Duplicate should not be submitted again");
 app.lastVaultText.clear();app.vaultResult=V::idle;
 // Exercise the actual overlapped Win32 pipe writer only with synthetic data.
 const std::string secret(32,'a'),body=winrt::to_string(winrt::hstring(source));
 for(char reply:{'S','D','E','?'}){
  const auto name=L"\\\\.\\pipe\\snapliq-vault-tests-"+std::to_wstring(GetCurrentProcessId())+std::wstring(1,wchar_t(reply=='?'?'U':reply));
  auto server=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX,PIPE_TYPE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,1024,1024,1000,nullptr);
  expect(server!=INVALID_HANDLE_VALUE,"Create test pipe");
  auto client=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
  expect(client!=INVALID_HANDLE_VALUE,"Open test pipe");
  bool correct=false;
  std::thread stub([&]{
   if(!ConnectNamedPipe(server,nullptr)&&GetLastError()!=ERROR_PIPE_CONNECTED)return;
   std::array<char,1024> data{};DWORD n=0;
   if(!ReadFile(server,data.data(),DWORD(data.size()),&n,nullptr)||n!=36+body.size())return;
   DWORD length=0;std::memcpy(&length,data.data()+32,4);
   correct=std::string(data.data(),32)==secret&&length==body.size()&&std::string(data.data()+36,length)==body;
   WriteFile(server,&reply,1,&n,nullptr);
  });
  auto res=prompt_vault::exchange(client,secret,body);
  CloseHandle(client);stub.join();CloseHandle(server);
  expect(correct,"Pipe frame must preserve the edited UTF-8 text");
  expect(res==(reply=='S'?V::saved:reply=='D'?V::duplicate:reply=='E'?V::failed:V::unconfirmed),"Unexpected save acknowledgement");
 }
 expect(prompt_vault::exchange(nullptr,secret,"")==V::failed,"Empty frame must be rejected");
 expect(prompt_vault::exchange(nullptr,secret,std::string(prompt_vault::maxBytes+1,'x'))==V::tooLong,"Oversized frame must be rejected");
}
void screenshotChecks(){
 const auto previous=localization::language();
 MONITORINFO info{sizeof(info)};
 expect(GetMonitorInfo(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&info)!=FALSE,"No reference monitor");
 app.desktop=std::make_unique<Desktop>();
 app.desktop->bounds=info.rcMonitor;
 app.desktop->image=Image{64,48,std::vector<uint8_t>(64*48*4,255)};
 app.activePoint={16,16};app.selected=false;app.windowMode=false;app.dragging=false;
 app.candidate={1,1,5,5};app.candidateValid=true;
 expect(app.canExport()&&app.current().width==64,"An unconfirmed hover must not determine the exported pixels");
 const auto frame=app.currentRect();
 expect(frame.width==info.rcMonitor.right-info.rcMonitor.left&&frame.height==info.rcMonitor.bottom-info.rcMonitor.top,"Initial actions should target one monitor");
 HDC dc=CreateCompatibleDC(nullptr);
 expect(dc!=nullptr,"Cannot create a synthetic toolbar context");
 for(auto language:{localization::Language::simplifiedChinese,localization::Language::english}){
  localization::setLanguage(language);
  for(UINT dpi:{96u,144u,192u}){
   auto font=CreateFontW(-MulDiv(13,dpi,96),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe UI");
   auto previousFont=SelectObject(dc,font);
   app.paintBars(dc,dpi);
   expect(app.bar.top>app.modeBar.bottom,"Initial actions must not overlap modes");
   for(int id:{REGION,RECORD,OCR,COPY,SAVE,SAVE_MENU,SAVEAS,CANCEL_SHOT,DONE_SHOT}){
    auto action=std::find_if(app.actionBoxes.begin(),app.actionBoxes.end(),[&](const auto& box){return box.id==id;});
    expect(action!=app.actionBoxes.end(),"Missing initial action");
    auto bounds=id==REGION||id==RECORD?app.modeBar:app.bar;
    auto rect=action->rect;
    expect(rect.right>rect.left&&rect.bottom>rect.top&&rect.left>=bounds.left&&rect.top>=bounds.top&&
           rect.right<=bounds.right&&rect.bottom<=bounds.bottom,"Hit box outside toolbar");
   }
   SelectObject(dc,previousFont);DeleteObject(font);
  }
 }
 app.windowMode=true;expect(!app.canExport(),"Unconfirmed window must not export a whole display");
 app.windowMode=false;app.selected=true;app.selection={1,2,13,15};
 auto image=app.current();expect(image.width==13&&image.height==15,"Explicit selection must override display");
 app.paintBars(dc,96);
 expect(app.actionBoxes.size()==9,"Confirmed crop lost actions");
 app.saveStage=SaveStage::naming;app.paintBars(dc,96);
 expect(!app.canExport()&&app.actionBoxes.size()==1&&app.actionBoxes.front().id==CANCEL_SHOT,"Naming must allow cancellation only");
 app.saveStage=SaveStage::writing;app.paintBars(dc,96);
 expect(!app.canExport()&&app.actionBoxes.empty(),"Do not interrupt commit or submit twice");
 app.saveStage=SaveStage::idle;app.selected=false;app.desktop.reset();DeleteDC(dc);
 SYSTEMTIME time{};time.wYear=2026;time.wMonth=12;time.wDay=14;time.wHour=1;time.wMinute=2;time.wSecond=3;time.wMilliseconds=4;
 expect(screenshotName(image,false,time)==L"Snapliq_20261214_010203_004.png","Disabled naming fallback failed");
 expect(screenshotName(image,true,time)==L"Snapliq_20261214_010203_004.png","Small image fallback failed");
 expect(IsDlgButtonChecked(app.settings,SMART_NAMES)==BST_CHECKED,"Smart names should default to on");
 CheckDlgButton(app.settings,SMART_NAMES,BST_UNCHECKED);app.command(SMART_NAMES);
 expect(readInt(L"smartScreenshotNames",1)==0,"Smart naming opt-out did not persist");
 localization::setLanguage(previous);
}
}
int main(){
 // The App singleton only reads existing preferences during construction. All
 // test writes go into this unique key, removed again on exit.
 const auto testKey=L"Software\\Snapliq\\LocalizationTest-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
 PREFS=testKey.c_str();int result=0;
 try{
  winrt::init_apartment(winrt::apartment_type::single_threaded);
  INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES};InitCommonControlsEx(&controls);
  for(const auto& entry:std::vector<std::pair<const wchar_t*,WNDPROC>>{{L"SnapliqSettings",SettingsProc},{L"SnapliqOCR",OCRProc}}){
   WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=entry.first;cls.lpfnWndProc=entry.second;
   expect(RegisterClassW(&cls)!=0,"Could not register fixture class");
  }
  localization::setLanguage(localization::fromPreference(readString(L"interfaceLanguage")));
  expect(localization::language()==localization::Language::simplifiedChinese,"Fresh install should use Simplified Chinese");
  app.host=CreateWindowW(L"STATIC",L"fixture",0,0,0,1,1,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
  app.showSettings();ShowWindow(app.settings,SW_HIDE);
  expect(windowText(app.settings)==L"Snapliq 设置","Settings should start in Chinese");
  screenshotChecks();
  const auto settingsWindow=app.settings;
  const WORD draftKey=MAKEWORD('Q',HOTKEYF_CONTROL|HOTKEYF_SHIFT);
  SendMessageW(app.hotkeyControl,HKM_SETHOTKEY,draftKey,0);
  CheckDlgButton(app.settings,ORB_LOCK,BST_CHECKED);
  SendDlgItemMessageW(app.settings,ORB_SIZE,TBM_SETPOS,TRUE,72);
  app.ocrWindow=CreateWindowW(L"SnapliqOCR",L"提取文字 · Snapliq",WS_OVERLAPPED,0,0,400,300,app.host,nullptr,GetModuleHandleW(nullptr),nullptr);
  app.ocrEdit=CreateWindowW(L"EDIT",L"",WS_CHILD|ES_MULTILINE,0,0,350,200,app.ocrWindow,nullptr,GetModuleHandleW(nullptr),nullptr);
  app.addOCRControls();vaultChecks();
  const std::wstring edited=L"已编辑的中文 OCR\r\nEdited English text";
  SetWindowTextW(app.ocrEdit,edited.c_str());SendMessageW(app.ocrEdit,EM_SETSEL,2,8);
  // A pre-existing capture selection must survive a UI-language change.
  app.desktop=std::make_unique<Desktop>();app.desktop->image.width=23;app.selected=true;app.selection={-20,10,320,180};
  chooseLanguage(1);
  expect(windowText(GetDlgItem(app.settings,SMART_NAMES))==L"Name screenshots from their content on this PC","Smart name setting must translate");
  expect(IsDlgButtonChecked(app.settings,SMART_NAMES)==BST_UNCHECKED,"Language switch must retain smart naming opt-out");
  expect(windowText(app.settings)==L"Snapliq Settings","Settings title should update immediately");
  expect(windowText(GetDlgItem(app.settings,REGION))==L"Take screenshot","Settings actions should update immediately");
  expect(readString(L"interfaceLanguage")==L"en","English should persist");
  expect(app.settings==settingsWindow,"Language switching must not recreate settings");
  expect(SendMessageW(app.hotkeyControl,HKM_GETHOTKEY,0,0)==draftKey,"Unsaved shortcut edits must survive switching");
  expect(IsDlgButtonChecked(app.settings,ORB_LOCK)==BST_CHECKED,"Checkbox state must survive switching");
  expect(SendDlgItemMessageW(app.settings,ORB_SIZE,TBM_GETPOS,0,0)==72,"Slider value must survive switching");
  expect(windowText(app.ocrWindow)==L"Extract text · Snapliq","OCR window title should translate");
  expect(windowText(GetDlgItem(app.ocrWindow,1))==L"Copy text","OCR action should translate");
  expect(windowText(GetDlgItem(app.ocrWindow,OCR_VAULT))==L"Save to Prompt Vault Pro","OCR save action should translate");
  expect(windowText(app.ocrEdit)==edited,"OCR text must not be translated or reset");
  DWORD start=0,end=0;SendMessageW(app.ocrEdit,EM_GETSEL,reinterpret_cast<WPARAM>(&start),reinterpret_cast<LPARAM>(&end));
  expect(start==2&&end==8,"OCR selection must survive switching");
  expect(app.selected&&app.selection.x==-20&&app.selection.width==320&&app.desktop->image.width==23,"Capture selection and image must survive switching");
  app.setOCRPlaceholder(App::OCRPlaceholder::loading);chooseLanguage(0);
  expect(windowText(app.ocrEdit)==L"正在本地识别中文和英文…","An untouched OCR progress prompt should translate");
  expect(readString(L"interfaceLanguage")==L"zh-Hans","Chinese should persist");
  // Simulate typing over a progress prompt; EN_CHANGE must protect that content.
  SetWindowTextW(app.ocrEdit,edited.c_str());
  SendMessageW(app.ocrWindow,WM_COMMAND,MAKEWPARAM(0,EN_CHANGE),reinterpret_cast<LPARAM>(app.ocrEdit));
  chooseLanguage(1);expect(windowText(app.ocrEdit)==edited,"Typing over progress must protect OCR content");
  localization::setLanguage(localization::Language::simplifiedChinese);
  localization::setLanguage(localization::fromPreference(readString(L"interfaceLanguage")));
  expect(localization::language()==localization::Language::english,"Persisted preference should restore on next launch");
  expect(localization::fromPreference(L"unsupported")==localization::Language::simplifiedChinese,"Unknown preference should safely fall back to Chinese");
  std::cout<<"Windows localization: "<<checks<<" checks passed\n";
 }catch(const winrt::hresult_error& error){std::cerr<<winrt::to_string(error.message())<<'\n';result=1;}
 catch(const std::exception& error){std::cerr<<error.what()<<'\n';result=1;}
 if(app.ocrWindow)DestroyWindow(app.ocrWindow);app.ocrWindow=app.ocrEdit=nullptr;
 if(app.settings)DestroyWindow(app.settings);app.settings=nullptr;
 if(app.host)DestroyWindow(app.host);app.host=nullptr;app.desktop.reset();
 RegDeleteTreeW(HKEY_CURRENT_USER,testKey.c_str());return result;
}
