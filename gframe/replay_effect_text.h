#ifndef YGO_REPLAY_EFFECT_TEXT_H
#define YGO_REPLAY_EFFECT_TEXT_H
#include <cstdint>
#include <cwctype>
#include <string>
#include <vector>
namespace ygo {
struct ReplayEffectParagraph { int number; std::wstring text; };
inline std::wstring TrimReplayEffect(const std::wstring& text) {
    auto a=text.find_first_not_of(L" \t\r\n\u3000");
    if(a==std::wstring::npos) return {};
    return text.substr(a,text.find_last_not_of(L" \t\r\n\u3000")-a+1);
}
inline int ReplayEffectNumber(const std::wstring& text) {
    auto s=TrimReplayEffect(text);
    if(s.empty()) return 0;
    if(s[0]>=L'①' && s[0]<=L'⑳') return s[0]-L'①'+1;
    size_t i=0;bool paren=s[0]==L'(' || s[0]==L'（';if(paren) ++i;
    int value=0,digits=0;
    while(i<s.size() && digits<2) {
        wchar_t c=s[i];int digit=c>=L'0'&&c<=L'9'?c-L'0':c>=L'０'&&c<=L'９'?c-L'０':-1;
        if(digit<0) break;
        value=value*10+digit;++i;++digits;
    }
    if(!digits || value<1 || value>20) return 0;
    if(i==s.size()) return paren?0:value;
    const std::wstring separators=paren?L")）":L":：.．、)） \t\u3000";
    return separators.find(s[i])!=std::wstring::npos?value:0;
}
inline std::vector<ReplayEffectParagraph> SplitReplayEffects(const std::wstring& text) {
    std::vector<ReplayEffectParagraph> numbered,lines;
    for(size_t a=0;a<text.size();) {
        auto b=text.find(L'\n',a);if(b==std::wstring::npos) b=text.size();
        auto line=TrimReplayEffect(text.substr(a,b-a));a=b+1;
        if(line.empty()) continue;
        int number=ReplayEffectNumber(line);
        if(number) numbered.push_back({number,line});
        else if(!numbered.empty()) numbered.back().text+=L"\n"+line;
        // A bullet continues the previous effect; a new line can delimit unnumbered effects.
        if(!lines.empty() && std::wstring(L"●•・※").find(line[0])!=std::wstring::npos)
            lines.back().text+=L"\n"+line;
        else if(!((line.find(L"这个卡名")==0 || line.find(L"此卡名")==0) && line.find(L"1回合")!=std::wstring::npos))
            lines.push_back({number,line});
    }
    return numbered.empty()?lines:numbered;
}
inline std::wstring NormalizeReplayEffect(const std::wstring& text) {
    std::wstring result;
    for(wchar_t c:text) if(!std::iswspace(c) && !std::iswpunct(c) && !(c>=L'①'&&c<=L'⑳')) result+=c;
    return result;
}
// Description strings are preferred. Numbered paragraph/description-slot matching is a fallback.
inline std::wstring FindReplayEffect(const std::wstring& text,const std::wstring& description,
                                     uint32_t code,uint32_t originalCode,uint32_t desc) {
    auto blocks=SplitReplayEffects(text);
    int explicitNumber=ReplayEffectNumber(description);
    for(wchar_t c:description) if(c>=L'①' && c<=L'⑳') {
        int n=c-L'①'+1;
        if(explicitNumber && explicitNumber!=n) {explicitNumber=0;break;}
        explicitNumber=n;
    }
    auto needle=NormalizeReplayEffect(description);
    const ReplayEffectParagraph* match=nullptr;
    if(needle.size()>=4) for(const auto& block:blocks) {
        if(NormalizeReplayEffect(block.text).find(needle)==std::wstring::npos) continue;
        if(match) {match=nullptr;break;}
        match=&block;
    }
    if(match) return match->text;
    if(explicitNumber) {
        const ReplayEffectParagraph* numbered=nullptr;
        for(const auto& block:blocks) if(block.number==explicitNumber) {
            if(numbered) return description;
            numbered=&block;
        }
        if(numbered) return numbered->text;
    }
    auto source=desc>>4;
    if(desc>0x7ff && (source==code || source==originalCode)) {
        int index=desc&0xf;
        const ReplayEffectParagraph* numbered=nullptr;
        for(const auto& block:blocks) if(block.number==index+1) {
            if(numbered) return description;
            numbered=&block;
        }
        if(numbered) return numbered->text;
        if(!blocks.empty() && blocks.front().number==0 && index<(int)blocks.size()) return blocks[index].text;
    }
    if(blocks.size()==1) return blocks.front().text;
    return description; // Never substitute the complete multi-effect card for an unknown effect.
}
}
#endif
