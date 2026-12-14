#include "snapliq_core.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>

namespace {
// Both native OCR adapters hand us UTF-8. Keep a conservative set of letters,
// digits and separators so a title is safe on macOS, NTFS and exFAT alike.
bool word(unsigned c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= 0xc0 && c <= 0x2af && c != 0xd7 && c != 0xf7) ||
        (c >= 0x370 && c <= 0x52f) || (c >= 0x3041 && c <= 0x30ff) ||
        (c >= 0x3400 && c <= 0x9fff) || (c >= 0xac00 && c <= 0xd7a3) ||
        (c >= 0x20000 && c <= 0x2fa1f);
}
bool privateLine(const std::string& folded) {
    for (auto part : {"@", "＠", "://", "www.", "/users/", "\\users\\", "password", "passcode",
                      "verificationcode", "one-timecode", "securitycode", "apikey", "api-key", "api_key",
                      "secret", "token", "bearer", "sk-", "ghp_", "验证码", "驗證碼", "密码", "密碼",
                      "口令", "密钥", "金鑰", "身份证", "手机号", "银行卡", "信用卡", "账户", "账号"})
        if (folded.find(part) != std::string::npos) return true;
    return false;
}
bool chromeLabel(std::string_view s) {
    for (auto label : {"file", "edit", "view", "window", "help", "settings", "home", "search",
                       "cancel", "done", "copy", "save", "save as", "new tab", "screenshot",
                       "screen recording", "airdrop", "extract text", "sign in", "log in",
                       "文件", "编辑", "窗口", "帮助", "设置", "首页", "搜索", "新标签页", "取消",
                       "完成", "复制", "保存", "另存为", "截图", "屏幕录制", "提取文字", "登录"})
        if (s == label) return true;
    return s.find("文件编辑") != s.npos || s.find("fileeditview") != s.npos;
}
}

double sl_title_candidate(const char* line, double height, double top, double confidence,
                          char* result, size_t capacity) {
    if (!line || !result || !capacity) return 0;
    result[0] = 0;
    const std::string_view text(line);
    if (text.empty() || text.size() > 1024 || !std::isfinite(height) || !std::isfinite(top) ||
        !std::isfinite(confidence) || confidence < 0.35) return 0;
    std::string name, folded;
    int digits=0, letters=0, units=0, run=0, suspicious=0;
    bool gap=false, separator=false, lastCJK=false, truncated=false;
    for (size_t i=0; i<text.size();) {
        const size_t start=i;
        unsigned c=static_cast<unsigned char>(text[i++]);
        const int extra=c<128 ? 0 : c<0xc2 || c>0xf4 ? -1 : c<0xe0 ? 1 : c<0xf0 ? 2 : 3;
        if (extra<0 || i+extra>text.size()) return 0;
        if (extra) c&=0x7f>>(extra+1);
        for (int k=0;k<extra;k++) {
            unsigned byte=static_cast<unsigned char>(text[i++]);
            if ((byte & 0xc0)!=0x80) return 0;
            c=(c<<6)|(byte&63);
        }
        if ((extra==2 && c<0x800) || (extra==3 && c<0x10000) ||
            (c>=0xd800 && c<=0xdfff) || c>0x10ffff) return 0;
        std::string token(text.substr(start,i-start));
        if (c>=0xff01 && c<=0xff5e) { c-=0xfee0; token=char(c); }
        if (c>32 && c!=0x3000) folded += (c>='A' && c<='Z') ? std::string(1,char(c+32)) : token;
        const bool digit=c>='0' && c<='9';
        const bool cjk=c>=0x3041;
        if (digit) ++digits;
        else if (word(c)) ++letters;
        else {
            if (c>32 && c!=0x3000 && c!='-' && c!='_' && c!='.' && c!=':') ++suspicious;
            gap=true; separator=separator || (c>32 && c!=0x3000); run=0; continue;
        }
        if (cjk) run=0;
        else if (++run>28) return 0; // opaque IDs, hashes and credentials
        if (!truncated && units+(cjk?2:1)<=40) {
            if (gap && !name.empty() && (separator || !(lastCJK && cjk))) name+=' ';
            name+=token;
            units+=cjk?2:1;
        } else truncated=true;
        gap=separator=false; lastCJK=cjk;
    }
    if (letters<2 || (letters<3 && !lastCJK) || digits>=6 || digits>letters+2 ||
        suspicious>letters/2+1 || name.empty() || name.size()>=capacity || privateLine(folded)) return 0;
    std::string lower=name;
    for (auto& c:lower) if (c>='A' && c<='Z') c=char(c+32);
    if (chromeLabel(lower) || chromeLabel(folded)) return 0;
    std::memcpy(result,name.c_str(),name.size()+1);
    // Prominent headings outrank small menu rows and long paragraphs. Normalize
    // vertical coordinates in both adapters (0 at the top of the exported crop).
    const double prominence=std::min(5.0,std::max(0.0,height)*65);
    return (1.0+prominence+std::min(letters,12)*0.085+
            (1.0-std::clamp(top,0.0,1.0))*0.75) * std::clamp(confidence,0.35,1.0)
            * (truncated?0.55:1.0) * (top<0.035 && height<0.025?0.45:1.0);
}
