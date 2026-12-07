#include "../gframe/ui_appearance.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <memory>
using namespace irr;
using namespace ygo;
void check(bool condition,const char* why) {if(!condition) throw std::runtime_error(why);}
bool contains(core::recti parent,core::recti child) {
    return child.UpperLeftCorner.X>=parent.UpperLeftCorner.X && child.UpperLeftCorner.Y>=parent.UpperLeftCorner.Y
        && child.LowerRightCorner.X<=parent.LowerRightCorner.X && child.LowerRightCorner.Y<=parent.LowerRightCorner.Y;
}
int main() {
    try {
        std::filesystem::create_directories("build-tools");
        const auto path=std::filesystem::path("build-tools/ui-palette-fixture.conf");
        UiPalette p;std::string error;
        check(LoadUiPalette("resource/themes/minimal/theme.conf",p,error),"Load shipped theme");
        check(p.background.color==0xfff5f5f7 && p.text.color==0xff1d1d1f,"Shipped palette colors");
        {std::ofstream f(path);f<<"format=1\naccent=#123456\ntext=invalid\n";}
        auto before=p.accent.color;
        check(!LoadUiPalette(path,p,error) && p.accent.color==before,"Malformed theme must not partially mutate palette");
        {std::ofstream f(path);f<<"format=9\n";}
        check(!LoadUiPalette(path,p,error),"Unsupported theme format");
        std::filesystem::remove(path);
        std::cout<<"PASS external palette, invalid pack fallback and version validation\n";
        SIrrlichtCreationParameters params;params.DriverType=video::EDT_NULL;params.WindowSize={1920,1080};
        auto* device=createDeviceEx(params);check(device!=nullptr,"Create headless device");
        auto* env=device->getGUIEnvironment();auto* original=env->getSkin();
        auto* menu=env->addWindow({0,0,280,220});menu->getCloseButton()->setVisible(false);
        auto* training=env->addWindow({0,0,900,300});training->getCloseButton()->setVisible(false);
        std::array<gui::IGUIButton*,5> buttons;
        for(int i=0;i<5;++i) buttons[i]=env->addButton({10,30+i*35,270,60+i*35},menu,100+i,L"Action");
        auto* input=env->addEditBox(L"9000",{85,95,200,120},true,training);
        auto* deck=env->addComboBox({160,25,740,50},training);deck->addItem(L"Deck A");deck->addItem(L"Deck B");deck->setSelected(1);
        auto* start=env->addButton({670,250,780,275},training,200,L"Start");
        auto classicInput=input->getRelativePosition();
        {
            UiAppearance appearance(env,device->getVideoDriver());appearance.BindMenu(menu,buttons);appearance.BindTraining(training);
            appearance.AddTrainingControl(input,{108,210,250,246});appearance.AddTrainingControl(deck,{146,110,538,144});
            appearance.AddTrainingControl(start,{550,430,668,466});appearance.AddPrimaryButton(start);
            for(auto viewport:{core::dimension2du(800,500),{1024,640},{1280,720},{1920,1080},{2560,1080},{640,480}}) {
                appearance.Apply(true);appearance.Layout(viewport);
                auto screen=core::recti(0,0,(int)viewport.Width,(int)viewport.Height);
                check(contains(screen,menu->getRelativePosition()),"Modern menu stays in viewport");
                check(contains(screen,training->getRelativePosition()),"Modern training form stays in viewport");
                auto local=core::recti(0,0,menu->getRelativePosition().getWidth(),menu->getRelativePosition().getHeight());
                for(size_t i=0;i<buttons.size();++i) {
                    auto r=buttons[i]->getRelativePosition();check(contains(local,r),"Menu button stays inside panel");
                    if(i) check(buttons[i-1]->getRelativePosition().LowerRightCorner.Y<r.UpperLeftCorner.Y,"Menu buttons do not overlap");
                }
                auto form=core::recti(0,0,training->getRelativePosition().getWidth(),training->getRelativePosition().getHeight());
                for(auto* e:std::array<gui::IGUIElement*,3>{input,deck,start}) check(contains(form,e->getRelativePosition()),"Training fields stay inside panel");
            }
            std::cout<<"PASS responsive layout at six resolutions, menu ordering and form bounds\n";
            appearance.Apply(false);appearance.Layout({1024,640});
            check(env->getSkin()==original,"Classic skin restored");check(input->getRelativePosition()==classicInput,"Classic field layout restored");
            check(std::wstring(input->getText())==L"9000" && deck->getSelected()==1,"Theme switch preserves form values");
            for(int i=0;i<20;++i) {
                appearance.Apply(true);appearance.Layout({1024,640});
                check(buttons[0]->getOverrideFont()!=nullptr,"Modern font restored after switching");
                appearance.SetShellVisible(false);check(env->getSkin()==original,"Duel and deck keep classic skin");
                appearance.SetShellVisible(true);check(env->getSkin()!=original,"Menu restores minimal skin");
                appearance.Apply(false);appearance.Layout({1024,640});
            }
            appearance.Apply(true);appearance.Layout({1024,640});
            device->getVideoDriver()->beginScene();appearance.DrawBackground();env->drawAll();device->getVideoDriver()->endScene();
            check(!menu->getDrawTitlebar() && !training->getDrawTitlebar(),"Minimal panels omit legacy titlebars");
            std::cout<<"PASS repeated theme switches, preserved inputs, scene isolation and headless draw\n";
        }
        device->drop();std::cout<<"ALL UI APPEARANCE TESTS PASSED\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
