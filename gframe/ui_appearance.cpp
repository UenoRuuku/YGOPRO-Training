#include "ui_appearance.h"
#include "CGUITTFont.h"
#include "../irrlicht/source/Irrlicht/CGUISkin.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
namespace ygo {
using namespace irr;
namespace {
core::recti inset(core::recti r,int n) {
    r.UpperLeftCorner+=core::vector2di(n,n);r.LowerRightCorner-=core::vector2di(n,n);return r;
}
// Batch the existing pixel-aligned strips into one draw, preserving clipping.
// The previous per-strip calls cost about forty submissions for every field zone.
void rounded(video::IVideoDriver* driver,core::recti r,int radius,video::SColor color,const core::recti* clip) {
    constexpr int MaxRadius=32, MaxRects=1+2*MaxRadius;
    radius=std::max(0,std::min({radius,MaxRadius,r.getWidth()/2,r.getHeight()/2}));
    if(r.getWidth()<=0 || r.getHeight()<=0) return;
    if(!radius) {driver->draw2DRectangle(color,r,clip);return;}
    std::array<video::S3DVertex,4*MaxRects> vertices;
    std::array<u16,6*MaxRects> indices;
    u16 count=0;
    auto strip=[&](core::recti area) {
        if(clip) area.clipAgainst(*clip);
        if(!area.isValid()) return;
        u16 v=count*4,i=count*6;
        const float x=(float)area.UpperLeftCorner.X,y=(float)area.UpperLeftCorner.Y;
        const float x2=(float)area.LowerRightCorner.X,y2=(float)area.LowerRightCorner.Y;
        vertices[v]=video::S3DVertex(x,y,0,0,0,1,color,0,0);
        vertices[v+1]=video::S3DVertex(x2,y,0,0,0,1,color,0,0);
        vertices[v+2]=video::S3DVertex(x,y2,0,0,0,1,color,0,0);
        vertices[v+3]=video::S3DVertex(x2,y2,0,0,0,1,color,0,0);
        indices[i]=v;indices[i+1]=v+1;indices[i+2]=v+2;
        indices[i+3]=v+2;indices[i+4]=v+1;indices[i+5]=v+3;
        ++count;
    };
    strip({r.UpperLeftCorner.X,r.UpperLeftCorner.Y+radius,r.LowerRightCorner.X,r.LowerRightCorner.Y-radius});
    for(int y=0;y<radius;++y) {
        float dy=radius-y-0.5f;
        int dx=(int)std::ceil(radius-std::sqrt(radius*radius-dy*dy));
        strip({r.UpperLeftCorner.X+dx,r.UpperLeftCorner.Y+y,r.LowerRightCorner.X-dx,r.UpperLeftCorner.Y+y+1});
        strip({r.UpperLeftCorner.X+dx,r.LowerRightCorner.Y-y-1,r.LowerRightCorner.X-dx,r.LowerRightCorner.Y-y});
    }
    if(!count) return;
    video::SMaterial material;
    material.Lighting=false;material.ZWriteEnable=video::EZW_OFF;material.ZBuffer=video::ECFN_NEVER;
    material.MaterialType=color.getAlpha()<255?video::EMT_TRANSPARENT_VERTEX_ALPHA:video::EMT_SOLID;
    driver->setMaterial(material);
    driver->draw2DVertexPrimitiveList(vertices.data(),count*4,indices.data(),count*2);
}
class MinimalSkin final : public gui::CGUISkin {
public:
    MinimalSkin(gui::IGUIEnvironment* env,video::IVideoDriver* driver,const UiPalette& palette)
        :CGUISkin(gui::EGST_WINDOWS_CLASSIC,driver),env_(env),driver_(driver),p_(palette) {
        for(int i=0;i<gui::EGDC_COUNT;++i) setColor((gui::EGUI_DEFAULT_COLOR)i,p_.text);
        for(auto c:{gui::EGDC_3D_DARK_SHADOW,gui::EGDC_3D_SHADOW,gui::EGDC_3D_HIGH_LIGHT,gui::EGDC_3D_LIGHT,
            gui::EGDC_ACTIVE_BORDER,gui::EGDC_INACTIVE_BORDER}) setColor(c,p_.border);
        setColor(gui::EGDC_3D_FACE,p_.surface);setColor(gui::EGDC_WINDOW,p_.panel);
        setColor(gui::EGDC_APP_WORKSPACE,p_.background);setColor(gui::EGDC_GRAY_TEXT,p_.muted);
        setColor(gui::EGDC_HIGH_LIGHT,p_.accent);setColor(gui::EGDC_HIGH_LIGHT_TEXT,video::SColor(0xffffffff));
        setColor(gui::EGDC_TOOLTIP_BACKGROUND,p_.panel);setColor(gui::EGDC_SCROLLBAR,p_.surface);
        setColor(gui::EGDC_EDITABLE,p_.panel);setColor(gui::EGDC_FOCUSED_EDITABLE,p_.panel);
        setColor(gui::EGDC_GRAY_EDITABLE,p_.surface);setColor(gui::EGDC_GRAY_WINDOW_SYMBOL,p_.muted);
        setColor(gui::EGDC_ICON_HIGH_LIGHT,video::SColor(0xffffffff));
        setSize(gui::EGDS_BUTTON_PRESSED_TEXT_OFFSET_X,0);setSize(gui::EGDS_BUTTON_PRESSED_TEXT_OFFSET_Y,0);
        setSize(gui::EGDS_TITLEBARTEXT_DISTANCE_X,12);setSize(gui::EGDS_TITLEBARTEXT_DISTANCE_Y,2);
    }
    std::set<gui::IGUIButton*> primary;
    void draw3DButtonPaneStandard(gui::IGUIElement* e,const core::recti& r,const core::recti* c) override {button(e,r,c,false);}
    void draw3DButtonPanePressed(gui::IGUIElement* e,const core::recti& r,const core::recti* c) override {button(e,r,c,true);}
    void draw3DSunkenPane(gui::IGUIElement* e,video::SColor,bool,bool fill,const core::recti& r,const core::recti* c) override {
        bool focus=e && env_->hasFocus(e) && e->isEnabled();
        rounded(driver_,r,6,focus?p_.accent:p_.border,c);
        if(fill) rounded(driver_,inset(r,focus?2:1),focus?4:5,p_.panel,c);
    }
    core::recti draw3DWindowBackground(gui::IGUIElement*,bool title,video::SColor,const core::recti& r,
        const core::recti* c,core::recti* client) override {
        auto area=inset(r,1);if(title) area.UpperLeftCorner.Y+=getSize(gui::EGDS_WINDOW_BUTTON_WIDTH)+6;
        if(client) *client=area;
        else {
            auto shadow=r;shadow+=core::vector2di(0,5);
            rounded(driver_,shadow,16,video::SColor(12,0,0,0),c);
            rounded(driver_,r,16,p_.border,c);rounded(driver_,inset(r,1),15,p_.panel,c);
        }
        return core::recti(r.UpperLeftCorner.X+16,r.UpperLeftCorner.Y+3,r.LowerRightCorner.X-24,area.UpperLeftCorner.Y);
    }
    void draw3DMenuPane(gui::IGUIElement*,const core::recti& r,const core::recti* c) override {
        rounded(driver_,r,6,p_.border,c);rounded(driver_,inset(r,1),5,p_.panel,c);
    }
    void draw3DToolBar(gui::IGUIElement* e,const core::recti& r,const core::recti* c) override {draw3DMenuPane(e,r,c);}
    void draw3DTabButton(gui::IGUIElement*,bool active,const core::recti& r,const core::recti* c,gui::EGUI_ALIGNMENT) override {
        rounded(driver_,r,6,active?p_.panel:p_.surface,c);
        if(active) driver_->draw2DRectangle(p_.accent,{r.UpperLeftCorner.X+6,r.LowerRightCorner.Y-2,r.LowerRightCorner.X-6,r.LowerRightCorner.Y},c);
    }
    void draw3DTabBody(gui::IGUIElement*,bool border,bool background,const core::recti& r,const core::recti* c,s32,gui::EGUI_ALIGNMENT) override {
        if(border) rounded(driver_,r,8,p_.border,c);
        if(background) rounded(driver_,inset(r,border?1:0),7,p_.panel,c);
    }
private:
    void button(gui::IGUIElement* e,const core::recti& r,const core::recti* c,bool pressed) {
        bool enabled=!e || e->isEnabled(),hover=e && env_->getHovered()==e;
        bool primaryButton=e && e->getType()==gui::EGUIET_BUTTON && primary.count(static_cast<gui::IGUIButton*>(e));
        auto fill=primaryButton?(pressed||hover?p_.accentHover:p_.accent):(pressed||hover?p_.hover:p_.surface);
        if(!enabled) fill=p_.surface;
        bool focused=enabled && e && env_->hasFocus(e);
        auto border=focused?p_.accent:(primaryButton&&enabled?fill:p_.border);
        int radius=std::min(9,r.getHeight()/3),stroke=focused?2:1;
        rounded(driver_,r,radius,border,c);rounded(driver_,inset(r,stroke),radius-stroke,fill,c);
        if(primaryButton) static_cast<gui::IGUIButton*>(e)->setOverrideColor(enabled?video::SColor(0xffffffff):p_.muted);
    }
    gui::IGUIEnvironment* env_;video::IVideoDriver* driver_;UiPalette p_;
};
std::string trim(std::string s) {
    auto first=s.find_first_not_of(" \t\r\n");return first==std::string::npos?"":s.substr(first,s.find_last_not_of(" \t\r\n")-first+1);
}
}
bool LoadUiPalette(const std::filesystem::path& path,UiPalette& palette,std::string& error) {
    std::ifstream in(path);if(!in) {error="Theme file is unavailable; using built-in Minimal Light.";return false;}
    UiPalette candidate;std::map<std::string,video::SColor*> colors={
        {"background",&candidate.background},{"panel",&candidate.panel},{"surface",&candidate.surface},
        {"text",&candidate.text},{"muted",&candidate.muted},{"border",&candidate.border},
        {"accent",&candidate.accent},{"accent_hover",&candidate.accentHover},{"hover",&candidate.hover}};
    std::string line;bool version=false;
    while(std::getline(in,line)) {
        line=trim(line);if(line.empty() || line[0]=='#') continue;
        auto sep=line.find('=');if(sep==std::string::npos) {error="Invalid theme entry.";return false;}
        auto key=trim(line.substr(0,sep)),value=trim(line.substr(sep+1));
        if(key=="format") {if(value!="1") {error="Unsupported theme format.";return false;}version=true;continue;}
        auto it=colors.find(key);
        if(it==colors.end() || value.size()!=7 || value[0]!='#' || value.find_first_not_of("0123456789abcdefABCDEF",1)!=std::string::npos) {
            error="Invalid theme color: "+key;return false;
        }
        *it->second=video::SColor(0xff000000u|(u32)std::stoul(value.substr(1),nullptr,16));
    }
    if(!version) {error="Theme format is missing.";return false;}
    palette=candidate;error.clear();return true;
}
core::recti UiPlacement::Scale(const core::recti& r) const {
    return core::recti((int)std::lround(r.UpperLeftCorner.X*scale),(int)std::lround(r.UpperLeftCorner.Y*scale),
        (int)std::lround(r.LowerRightCorner.X*scale),(int)std::lround(r.LowerRightCorner.Y*scale));
}
UiPlacement MinimalUiPlacement(core::dimension2du viewport) {
    UiPlacement p;p.scale=std::max(0.1f,std::min({viewport.Width/1024.f,viewport.Height/640.f,1.5f}));
    auto center=[&](int w,int h) {auto r=p.Scale(core::recti(0,0,w,h));r+=core::vector2di(((int)viewport.Width-r.getWidth())/2,((int)viewport.Height-r.getHeight())/2);return r;};
    p.menu=center(420,466);p.training=center(700,490);return p;
}
UiAppearance::UiAppearance(gui::IGUIEnvironment* env,video::IVideoDriver* driver):env_(env),driver_(driver),classic_(env->getSkin()) {
    classic_->grab();std::string error;
    LoadUiPalette(std::filesystem::path("themes/minimal/theme.conf"),palette_,error);
    modern_=new MinimalSkin(env,driver,palette_);modern_->setFont(classic_->getFont());
    modern_->setSpriteBank(classic_->getSpriteBank());
}
UiAppearance::~UiAppearance() {
    classic_->drop();modern_->drop();if(body_) body_->drop();if(heading_) heading_->drop();
}
void UiAppearance::BindMenu(gui::IGUIWindow* window,const std::array<gui::IGUIButton*,5>& buttons) {
    menu_=window;buttons_=buttons;
    title_=env_->addStaticText(L"YGO PRO",core::recti(),false,false,menu_);
    subtitle_=env_->addStaticText(L"\u4e13\u6ce8\u7ec3\u4e60\uff0c\u4eab\u53d7\u6bcf\u4e00\u6b21\u51b3\u6597\u3002",core::recti(),false,true,menu_);
    themeLabel_=env_->addStaticText(L"\u754c\u9762\u5916\u89c2",core::recti(),false,false,menu_);
    themes_=env_->addComboBox(core::recti(),menu_,COMBOBOX_UI_THEME);
    themes_->addItem(L"\u7ecf\u5178");themes_->addItem(L"\u6781\u7b80\u6d45\u8272");themes_->setMaxSelectionRows(2);
    title_->setOverrideColor(palette_.text);subtitle_->setOverrideColor(palette_.muted);
    AddPrimaryButton(buttons[0]);
}
void UiAppearance::BindTraining(gui::IGUIWindow* window) {
    training_=window;classicTrainingSize_=window->getRelativePosition().getSize();
    trainingTitle_=env_->addStaticText(L"\u5f00\u59cb\u4e00\u573a\u7ec3\u4e60",core::recti(),false,false,window);
    trainingSubtitle_=env_->addStaticText(L"\u9009\u62e9\u5361\u7ec4\uff0c\u8bbe\u5b9a\u8d77\u70b9\uff0c\u6309\u81ea\u5df1\u7684\u8282\u594f\u7ec3\u4e60\u3002",core::recti(),false,false,window);
    trainingTitle_->setOverrideColor(palette_.text);trainingSubtitle_->setOverrideColor(palette_.muted);
}
void UiAppearance::AddTrainingControl(gui::IGUIElement* control,const core::recti& modern) {
    if(control) trainingControls_.push_back({control,control->getRelativePosition(),modern});
}
void UiAppearance::AddPrimaryButton(gui::IGUIButton* button) {if(button) static_cast<MinimalSkin*>(modern_)->primary.insert(button);}
int UiAppearance::Selection() const {return themes_?themes_->getSelected():int(minimal_);}
void UiAppearance::Apply(bool minimal) {
    minimal_=minimal;if(themes_) themes_->setSelected(minimal?1:0);
    for(auto* button:static_cast<MinimalSkin*>(modern_)->primary) button->enableOverrideColor(false);
    for(auto& style:textStyles_) {
        style.text->setOverrideColor(minimal?palette_.text:style.color);
        style.text->enableOverrideColor(minimal || style.overrideColor);
        style.text->setBackgroundColor(minimal?palette_.surface:style.background);
        // Irrlicht enables the background when its color is assigned. Keep labels
        // and the phase toolbar transparent, including the first Classic apply.
        style.text->setDrawBackground(style.drawBackground);
    }
    if(!minimal) for(auto& dialog:dialogs_) dialog.window->setRelativePosition(dialog.classic);
    for(auto& style:listStyles_) style.list->setItemHeight(minimal?0:style.height);
    for(auto& style:tabStyles_) {style.tab->setBackgroundColor(minimal?palette_.panel:style.background);style.tab->setTextColor(minimal?palette_.text:style.text);}
    SetShellVisible(shell_);
    for(auto* window:{menu_,training_}) if(window) {window->setDrawTitlebar(!minimal);window->setDraggable(!minimal);}
    if(title_) {title_->setVisible(minimal);subtitle_->setVisible(minimal);}
    if(trainingTitle_) {trainingTitle_->setVisible(minimal);trainingSubtitle_->setVisible(minimal);}
}
void UiAppearance::SetShellVisible(bool shell) {
    shell_=shell;auto desired=minimal_?modern_:classic_;
    if(env_->getSkin()!=desired) env_->setSkin(desired);
}
void UiAppearance::RefreshFonts(float scale,const char* path) {
    if(body_ && fontScale_==scale && (!path || fontPath_==path)) return;
    auto oldBody=body_,oldHeading=heading_;body_=nullptr;heading_=nullptr;
    if(path) {
        fontPath_=path;
        body_=gui::CGUITTFont::createTTFont(env_,path,std::max(10,(int)std::lround(14*scale)));
        heading_=gui::CGUITTFont::createTTFont(env_,path,std::max(16,(int)std::lround(30*scale)));
    }
    if(!body_) {body_=classic_->getFont();body_->grab();}
    if(!heading_) {heading_=body_;heading_->grab();}
    modern_->setFont(body_);
    modern_->setSize(gui::EGDS_WINDOW_BUTTON_WIDTH,std::max(12,(int)std::lround(20*scale)));
    title_->setOverrideFont(heading_);subtitle_->setOverrideFont(body_);
    trainingTitle_->setOverrideFont(heading_);trainingSubtitle_->setOverrideFont(body_);
    for(auto* button:buttons_) button->setOverrideFont(minimal_?body_:nullptr);
    if(oldBody) oldBody->drop();if(oldHeading) oldHeading->drop();fontScale_=scale;
}
void UiAppearance::Layout(core::dimension2du viewport,const char* fontPath) {
    if(!menu_ || !training_) return;
    auto placement=MinimalUiPlacement(viewport);RefreshFonts(placement.scale,fontPath);
    for(auto& dialog:dialogs_) LayoutDialog(dialog.window,viewport);
    for(auto* button:buttons_) button->setOverrideFont(minimal_?body_:nullptr);
    for(auto& b:trainingControls_) {
        auto* font=minimal_?body_:nullptr;
        if(b.control->getType()==gui::EGUIET_STATIC_TEXT) static_cast<gui::IGUIStaticText*>(b.control)->setOverrideFont(font);
        else if(b.control->getType()==gui::EGUIET_BUTTON) static_cast<gui::IGUIButton*>(b.control)->setOverrideFont(font);
        else if(b.control->getType()==gui::EGUIET_EDIT_BOX) static_cast<gui::IGUIEditBox*>(b.control)->setOverrideFont(font);
    }
    auto scale=[&](core::recti r) {return placement.Scale(r);};
    if(minimal_) {
        menu_->setRelativePosition(placement.menu);training_->setRelativePosition(placement.training);
        title_->setRelativePosition(scale({32,26,388,67}));subtitle_->setRelativePosition(scale({32,78,388,112}));
        for(int i=0;i<5;++i) buttons_[i]->setRelativePosition(scale({32,142+i*48,388,182+i*48}));
        themeLabel_->setRelativePosition(scale({32,404,160,426}));themes_->setRelativePosition(scale({204,397,388,431}));
        trainingTitle_->setRelativePosition(scale({32,24,668,65}));trainingSubtitle_->setRelativePosition(scale({32,74,668,98}));
        for(auto& b:trainingControls_) b.control->setRelativePosition(scale(b.modern));
    } else {
        int x=((int)viewport.Width-280)/2,y=((int)viewport.Height-272)/2;
        menu_->setRelativePosition({x,y,x+280,y+272});
        for(int i=0;i<5;++i) buttons_[i]->setRelativePosition({10,30+i*35,270,60+i*35});
        themeLabel_->setRelativePosition({10,222,90,247});themes_->setRelativePosition({95,217,270,248});
        x=((int)viewport.Width-classicTrainingSize_.Width)/2;y=((int)viewport.Height-classicTrainingSize_.Height)/2;
        training_->setRelativePosition({x,y,x+classicTrainingSize_.Width,y+classicTrainingSize_.Height});
        for(auto& b:trainingControls_) b.control->setRelativePosition(b.classic);
        for(auto* button:buttons_) button->setOverrideFont(nullptr);
    }
}
void UiAppearance::CaptureControls() {
    textStyles_.clear();listStyles_.clear();tabStyles_.clear();
    auto visit=[&](auto&& self,gui::IGUIElement* e)->void {
        if(e->getType()==gui::EGUIET_STATIC_TEXT && e!=title_ && e!=subtitle_ && e!=trainingTitle_ && e!=trainingSubtitle_) {
            auto* t=static_cast<gui::IGUIStaticText*>(e);
            textStyles_.push_back({t,t->getOverrideColor(),t->getBackgroundColor(),t->isOverrideColorEnabled(),t->isDrawBackgroundEnabled()});
        }
        if(e->getType()==gui::EGUIET_LIST_BOX) {
            auto* list=static_cast<gui::IGUIListBox*>(e);auto* attrs=env_->getFileSystem()->createEmptyAttributes();
            list->serializeAttributes(attrs);listStyles_.push_back({list,attrs->getAttributeAsInt("ItemHeightOverride")});attrs->drop();
        }
        if(e->getType()==gui::EGUIET_TAB) {
            auto* tab=static_cast<gui::IGUITab*>(e);tabStyles_.push_back({tab,tab->getBackgroundColor(),tab->getTextColor()});
        }
        for(auto* child:e->getChildren()) self(self,child);
    };
    visit(visit,env_->getRootGUIElement());
}
void UiAppearance::BindDialog(gui::IGUIWindow* window) {
    if(!window) return;
    Dialog d{window,window->getRelativePosition(),{}};
    auto visit=[&](auto&& self,gui::IGUIElement* e)->void {
        for(auto* child:e->getChildren()) {
            if(child->isSubElement()) continue;
            d.controls.emplace_back(child,child->getRelativePosition());self(self,child);
        }
    };
    visit(visit,window);dialogs_.push_back(std::move(d));
}
void UiAppearance::BindConfirmationDialog(gui::IGUIWindow* window,gui::IGUIStaticText* text,
    gui::IGUIButton* yes,gui::IGUIButton* no) {
    BindDialog(window);confirmation_=window;confirmationText_=text;confirmationYes_=yes;confirmationNo_=no;
}
void UiAppearance::LayoutDialog(gui::IGUIElement* window,core::dimension2du viewport) {
    for(auto& d:dialogs_) if(d.window==window) {
        if(!minimal_) {
            for(auto& b:d.controls) b.first->setRelativePosition(b.second);
            if(window==confirmation_) {
                auto yes=confirmationYes_->getRelativePosition(),no=confirmationNo_->getRelativePosition();
                if((yes.UpperLeftCorner.X>no.UpperLeftCorner.X)!=confirmationNoFirst_) {
                    confirmationYes_->setRelativePosition(no);confirmationNo_->setRelativePosition(yes);
                }
                confirmationText_->setTextAlignment(gui::EGUIA_UPPERLEFT,gui::EGUIA_CENTER);
                confirmationText_->setOverrideFont(nullptr);
            }
            return;
        }
        if(window==confirmation_) {
            // Compact confirmation with a dedicated footer, independent of legacy button coordinates.
            UiPlacement p;p.scale=std::max(.1f,std::min({viewport.Width/484.f,viewport.Height/196.f,1.f}));
            confirmationText_->setOverrideFont(body_);
            confirmationText_->setTextAlignment(gui::EGUIA_UPPERLEFT,gui::EGUIA_UPPERLEFT);
            confirmationText_->setRelativePosition(p.Scale({20,30,440,110}));
            int h=std::max(172,(int)std::ceil(confirmationText_->getTextHeight()/p.scale)+96);
            h=std::min(h,(int)(viewport.Height/p.scale)-24);
            auto r=p.Scale({0,0,460,h});
            r+=core::vector2di(((int)viewport.Width-r.getWidth())/2,((int)viewport.Height-r.getHeight())/2);
            window->setRelativePosition(r);
            confirmationText_->setRelativePosition(p.Scale({20,30,440,h-64}));
            auto left=p.Scale({120,h-48,212,h-16}),right=p.Scale({248,h-48,340,h-16});
            confirmationYes_->setRelativePosition(confirmationNoFirst_?right:left);
            confirmationNo_->setRelativePosition(confirmationNoFirst_?left:right);
            return;
        }
        int w=d.classic.getWidth()+32,h=d.classic.getHeight()+24;
        UiPlacement p;p.scale=std::max(.1f,std::min({viewport.Width/(float)(w+24),viewport.Height/(float)(h+24),1.25f}));
        auto r=p.Scale({0,0,w,h});r+=core::vector2di(((int)viewport.Width-r.getWidth())/2,((int)viewport.Height-r.getHeight())/2);
        window->setRelativePosition(r);
        for(auto& b:d.controls) {
            auto local=b.second;
            if(b.first->getParent()==window) local+=core::vector2di(16,12);
            b.first->setRelativePosition(p.Scale(local));
            if(b.first->getType()==gui::EGUIET_LIST_BOX) static_cast<gui::IGUIListBox*>(b.first)->setItemHeight(std::max(16,(int)(24*p.scale)));
        }
        return;
    }
}
video::SColor UiAppearance::CardListColor(video::SColor classic) const {
    if(!minimal_) return classic;
    switch(classic.color) {
    case 0xffffffff:return palette_.panel;
    case 0xffd0d0d0:return palette_.surface;
    case 0xffffff00:return video::SColor(0xffdcecff);
    case 0xff0000ff:return palette_.accent;
    default:return classic;
    }
}
void UiAppearance::DrawPanel(const core::recti& r,bool elevated) {
    rounded(driver_,r,10,palette_.border,nullptr);rounded(driver_,inset(r,1),9,elevated?palette_.panel:palette_.surface,nullptr);
}
void UiAppearance::DrawBackground() {driver_->draw2DRectangle(palette_.background,core::recti(core::position2di(),core::dimension2di((int)driver_->getScreenSize().Width,(int)driver_->getScreenSize().Height)));}
}
