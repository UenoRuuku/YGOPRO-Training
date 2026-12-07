#include "../gframe/duel_view.h"
#include "../gframe/materials.h"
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
        auto* replay=env->addWindow({220,100,800,520});replay->getCloseButton()->setVisible(false);
        auto* list=env->addListBox({10,30,350,400},replay,300,true);list->addItem(L"Saved replay");list->setSelected(0);list->setItemHeight(18);
        auto* notice=env->addStaticText(L"Replay info",{360,60,570,250},false,true,replay);
        notice->setOverrideColor(video::SColor(0xff0000ff));notice->setBackgroundColor(video::SColor(0xffd0d0d0));
        auto* confirm=env->addButton({470,355,570,380},replay,301,L"Play");
        auto* tabs=env->addTabControl({10,25,300,90},training);auto* tab=tabs->addTab(L"Settings");
        tab->setBackgroundColor(video::SColor(0xff304050));tab->setTextColor(video::SColor(0xffd0e0f0));
        auto classicList=list->getRelativePosition();
        {
            UiAppearance appearance(env,device->getVideoDriver());appearance.BindMenu(menu,buttons);appearance.BindTraining(training);
            appearance.AddTrainingControl(input,{108,210,250,246});appearance.AddTrainingControl(deck,{146,110,538,144});
            appearance.AddTrainingControl(start,{550,430,668,466});appearance.AddPrimaryButton(start);
            appearance.BindDialog(replay);appearance.AddPrimaryButton(confirm);appearance.CaptureControls();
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
                auto popup=core::recti(0,0,replay->getRelativePosition().getWidth(),replay->getRelativePosition().getHeight());
                check(contains(screen,replay->getRelativePosition()),"Replay dialog stays in viewport");
                for(auto* e:std::array<gui::IGUIElement*,3>{list,notice,confirm}) check(contains(popup,e->getRelativePosition()),"Replay dialog children stay inside panel");
                check(notice->getOverrideColor()==appearance.Palette().text,"Legacy text uses readable modern color");
                check(env->getSkin()->getColor(gui::EGDC_FOCUSED_EDITABLE)==appearance.Palette().panel,"Focused inputs have a light background");
                auto form=core::recti(0,0,training->getRelativePosition().getWidth(),training->getRelativePosition().getHeight());
                for(auto* e:std::array<gui::IGUIElement*,3>{input,deck,start}) check(contains(form,e->getRelativePosition()),"Training fields stay inside panel");
            }
            std::cout<<"PASS responsive layout at six resolutions, menu ordering and form bounds\n";
            appearance.Apply(false);appearance.Layout({1024,640});
            check(replay->getRelativePosition()==core::recti(220,100,800,520),"Classic dialog placement restored");
            check(list->getRelativePosition()==classicList && list->getSelected()==0,"Replay layout and selected file preserved");
            check(notice->getOverrideColor().color==0xff0000ff && notice->getBackgroundColor().color==0xffd0d0d0,"Classic colors restored");
            check(tab->getBackgroundColor().color==0xff304050,"Classic tab background restored");
            auto* attrs=env->getFileSystem()->createEmptyAttributes();list->serializeAttributes(attrs);
            check(attrs->getAttributeAsInt("ItemHeightOverride")==18,"Classic row height restored");attrs->drop();
            check(env->getSkin()==original,"Classic skin restored");check(input->getRelativePosition()==classicInput,"Classic field layout restored");
            check(std::wstring(input->getText())==L"9000" && deck->getSelected()==1,"Theme switch preserves form values");
            for(int i=0;i<20;++i) {
                appearance.Apply(true);appearance.Layout({1024,640});
                check(buttons[0]->getOverrideFont()!=nullptr,"Modern font restored after switching");
                appearance.SetShellVisible(false);check(env->getSkin()!=original,"Duel and deck use modern skin");
                appearance.SetShellVisible(true);check(env->getSkin()!=original,"Menu restores minimal skin");
                appearance.Apply(false);appearance.Layout({1024,640});
            }
            appearance.Apply(true);appearance.Layout({1024,640});
            device->getVideoDriver()->beginScene();appearance.DrawBackground();env->drawAll();device->getVideoDriver()->endScene();
            check(!menu->getDrawTitlebar() && !training->getDrawTitlebar(),"Minimal panels omit legacy titlebars");
            std::cout<<"PASS repeated theme switches, preserved inputs, full-scene skin and headless draw\n";
        }
        for(auto viewport:{core::dimension2du(640,480),{800,500},{1024,640},{1280,720},{1920,1080},{2560,1080}}) {
            DuelView view(viewport);
            for(int rule=0;rule<2;++rule) for(int player=0;player<2;++player) {
                auto roundtrip=[&](video::S3DVertex* zone) {
                    auto center=(zone[0].Pos+zone[3].Pos)*.5f;auto screen=view.Project(center);auto back=view.BoardPoint(screen.X,screen.Y);
                    check(center.getDistanceFrom(back)<.0001f,"Field projection and picking round trip");
                    check(screen.X>306 && screen.X<1024 && screen.Y>65 && screen.Y<610,"All field zones fit the duel area");
                };
                for(int i=0;i<7;++i) if(rule || i<5) roundtrip(matManager.vFieldMzone[player][i]);
                for(int i=0;i<8;++i) if(!rule || i<6) roundtrip(matManager.vFieldSzone[player][i][rule]);
                roundtrip(matManager.vFieldDeck[player]);roundtrip(matManager.vFieldExtra[player]);
                roundtrip(matManager.vFieldGrave[player][rule]);roundtrip(matManager.vFieldRemove[player][rule]);
                for(int count:{1,5,6,10,20}) {
                    int i=count-1;auto pos=DuelView::HandPosition(player,count,i);auto at=view.Project(pos);
                    check(view.HitHand(at.X,at.Y,player,count)==i,"Pick topmost hand card including overlapping hands");
                    auto hover=DuelView::HandPosition(player,count,0,true);at=view.Project(hover);
                    check(view.HitHand(at.X,at.Y,player,count,0)==0,"Pick elevated hovered card first");
                    check(view.HitHand(310,320,player,count)==-1,"Empty space never picks a hand card");
                    for(int j=0;j<count;++j) {
                        auto edge=DuelView::HandPosition(player,count,j)+core::vector3df(.35f,.5f,0);at=view.Project(edge);
                        check(at.X>306 && at.X<1024 && at.Y>65 && at.Y<615,"Both hands stay inside duel area");
                    }
                }
            }
            auto a=view.Project({1,1,0}),b=view.Project({2,1,0}),c=view.Project({1,2,0}),deep=view.Project({1,1,2});
            check(a.getDistanceFrom(deep)<.0001f,"No perspective at different card heights");
            check(std::abs((b.X-a.X)*viewport.Width/1024.f-(c.Y-a.Y)*viewport.Height/640.f)<.001f,"Card proportions preserved at every aspect ratio");
        }
        std::cout<<"PASS orthographic field and hand picking, no perspective, aspect ratios, MR3/MR4 zones at six resolutions\n";
        device->drop();std::cout<<"ALL UI APPEARANCE TESTS PASSED\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
