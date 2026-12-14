#include "snapliq_core.h"
#include <iostream>
#include <stdexcept>
#include <string>
#include <limits>
int main(){
    char buffer[128]{};
    int count=0;
    auto check=[&](bool ok){ if(!ok)throw std::runtime_error("title case "+std::to_string(count+1)); ++count; };
    auto candidate=[&](const char* line,double height=.04,double top=.25,double conf=.95){
        return sl_title_candidate(line,height,top,conf,buffer,sizeof(buffer));
    };
    check(candidate("  春 季 旅 行 计 划  ")>0 && std::string(buffer)=="春季旅行计划");
    check(candidate("Q4 / Design: review?")>0 && std::string(buffer)=="Q4 Design review");
    check(candidate("Ｆｏｔｏｒ　２０２６")>0 && std::string(buffer)=="Fotor 2026");
    check(candidate("鹿与海 / 海边·夕阳")>0 && std::string(buffer)=="鹿与海 海边 夕阳");
    check(candidate("Résumé – 日本語")>0 && std::string(buffer)=="Résumé 日本語");
    check(candidate("../A:B-C_D.E")>0 && std::string(buffer)=="A B C D E");
    for(auto text:{"","...","Save As…","文件 编辑 显示 窗口 帮助","新标签页","12345","OTP 123 456",
        "電話 １３８００００００００", "验证码 1234","临时 密 码 test","Token: abc","api_key=demo",
        "test@example.com","https://site.test/path", "abcde123456", "averylongopaquecredentialstringfortest",
        "a\xf0\x80\x80\x80","a\xe2","a\xff","example \xed\xa0\x80"}) check(candidate(text)==0 && buffer[0]==0);
    const auto heading=candidate("项目计划",.08,.18);
    check(heading>candidate("First menu item",.015,.01));
    check(heading>candidate("A long paragraph with more words than a useful title",.06,.3));
    check(candidate("Good title",.1,.1,.01)==0);
    check(candidate("Good title",std::numeric_limits<double>::quiet_NaN())==0);
    check(sl_title_candidate("Good title",.1,.1,.8,buffer,3)==0);
    check(candidate("第一二三四五六七八九十第一二三四五六七八九十")>0 && std::string(buffer).size()<=60);
    check(candidate("美食")>0);
    std::cout<<"PASS "<<count<<" screenshot title checks\n";
}
