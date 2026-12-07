#include "../gframe/duel_view.h"
#include "../gframe/materials.h"
#include "../gframe/ui_appearance.h"
#include "../irrlicht/source/Irrlicht/CNullDriver.h"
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
class CountingDriver : public video::CNullDriver {
public:
    explicit CountingDriver(io::IFileSystem* fs):CNullDriver(fs,{1024,640}) {}
    int batches=0,rectangles=0;core::recti clip{0,0,1024,640};bool valid=true;
    using video::CNullDriver::draw2DRectangle;
    void draw2DRectangle(video::SColor color,const core::recti& rect,const core::recti* clipping=nullptr) override {
        ++rectangles;CNullDriver::draw2DRectangle(color,rect,clipping);
    }
    void draw2DVertexPrimitiveList(const void* raw,u32 count,const void* rawIndices,u32 primitives,
        video::E_VERTEX_TYPE type=video::EVT_STANDARD,scene::E_PRIMITIVE_TYPE primitive=scene::EPT_TRIANGLES,
        video::E_INDEX_TYPE indexType=video::EIT_16BIT) override {
        ++batches;
        auto* vertices=static_cast<const video::S3DVertex*>(raw);auto* indices=static_cast<const u16*>(rawIndices);
        valid=valid && type==video::EVT_STANDARD && primitive==scene::EPT_TRIANGLES && indexType==video::EIT_16BIT;
        for(u32 i=0;i<count;++i) valid=valid && vertices[i].Pos.X>=clip.UpperLeftCorner.X && vertices[i].Pos.X<=clip.LowerRightCorner.X
            && vertices[i].Pos.Y>=clip.UpperLeftCorner.Y && vertices[i].Pos.Y<=clip.LowerRightCorner.Y;
        for(u32 i=0;i<primitives*3;++i) valid=valid && indices[i]<count;
        CNullDriver::draw2DVertexPrimitiveList(raw,count,rawIndices,primitives,type,primitive,indexType);
    }
};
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
        auto* phase=env->addStaticText(L"",{480,310,855,330});
        auto* phaseButton=env->addButton({0,0,50,20},phase,302,L"Phase");
        auto* transparentLabel=env->addStaticText(L"Player",{316,2,500,23});
        auto classicPhase=phase->getRelativePosition();
        auto classicList=list->getRelativePosition();
        {
            UiAppearance appearance(env,device->getVideoDriver());appearance.BindMenu(menu,buttons);appearance.BindTraining(training);
            appearance.AddTrainingControl(input,{108,210,250,246});appearance.AddTrainingControl(deck,{146,110,538,144});
            appearance.AddTrainingControl(start,{550,430,668,466});appearance.AddPrimaryButton(start);
            appearance.BindDialog(replay);appearance.AddPrimaryButton(confirm);appearance.CaptureControls();
            check(!appearance.Minimal(),"Appearance defaults to Classic");
            auto checkBackgrounds=[&]() {
                check(!phase->isDrawBackgroundEnabled(),"Phase strip stays transparent");
                check(!transparentLabel->isDrawBackgroundEnabled(),"Plain labels stay transparent");
                check(notice->isDrawBackgroundEnabled(),"Explicit panel backgrounds remain enabled");
                check(phase->getRelativePosition()==classicPhase && phaseButton->getParent()==phase,"Phase position and button parent preserved");
            };
            appearance.Apply(false);checkBackgrounds();
            for(auto viewport:{core::dimension2du(800,500),{1024,640},{1280,720},{1920,1080},{2560,1080},{640,480}}) {
                appearance.Apply(true);appearance.Layout(viewport);checkBackgrounds();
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
            appearance.Apply(false);appearance.Layout({1024,640});checkBackgrounds();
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
                appearance.Apply(false);appearance.Layout({1024,640});checkBackgrounds();
            }
            appearance.Apply(true);appearance.Layout({1024,640});
            device->getVideoDriver()->beginScene();appearance.DrawBackground();env->drawAll();device->getVideoDriver()->endScene();
            check(!menu->getDrawTitlebar() && !training->getDrawTitlebar(),"Minimal panels omit legacy titlebars");
            std::cout<<"PASS transparent phase and labels, filled panels, Classic default, repeated switches and headless draw\n";
        }
        auto* counter=new CountingDriver(env->getFileSystem());
        {
            UiAppearance appearance(env,counter);
            appearance.DrawPanel({20,20,200,120});
            check(counter->batches==2 && counter->rectangles==0 && counter->valid,"Rounded field panel uses two batched draws instead of forty strip draws");
            counter->batches=0;counter->clip={40,40,180,100};
            appearance.Apply(true);
            env->getSkin()->draw3DSunkenPane(nullptr,video::SColor(0xffffffff),false,true,{20,20,200,120},&counter->clip);
            check(counter->batches==2 && counter->valid,"Batched rounded geometry honors GUI clipping and valid indices");
            appearance.Apply(false);
        }
        counter->drop();
        std::cout<<"PASS rounded panel submissions reduced from 40 to 2, clipped geometry and valid indices\n";
        for(auto viewport:{core::dimension2du(640,480),{800,500},{1024,640},{1280,720},{1920,1080},{2560,1080}}) {
            DuelView view(viewport);
            auto bounds=[&](core::vector3df a,core::vector3df b) {
                auto p=view.Project(a),q=view.Project(b);
                core::rectf r(p.X,p.Y,q.X,q.Y);r.repair();return r;
            };
            auto strip=DuelView::PhaseStrip();
            core::rectf phases((float)strip.UpperLeftCorner.X,(float)strip.UpperLeftCorner.Y,(float)strip.LowerRightCorner.X,(float)strip.LowerRightCorner.Y);
            check(strip.LowerRightCorner.Y<DuelView::ChatTop,"Phase controls stay above chat");
            for(int rule=0;rule<2;++rule) for(int player=0;player<2;++player) {
                auto roundtrip=[&](video::S3DVertex* zone) {
                    auto center=(zone[0].Pos+zone[3].Pos)*.5f;auto screen=view.Project(center);auto back=view.BoardPoint(screen.X,screen.Y);
                    check(center.getDistanceFrom(back)<.0001f,"Field projection and picking round trip");
                    auto r=bounds(zone[0].Pos,zone[3].Pos);
                    check(r.UpperLeftCorner.X>306 && r.LowerRightCorner.X<1024
                        && r.UpperLeftCorner.Y>DuelView::HudBottom && r.LowerRightCorner.Y<DuelView::ChatTop,"Entire field zones fit below HUD and above chat");
                    check(!phases.isRectCollided(r),"Phase controls do not cover any MR3/MR4 zone");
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
                        for(bool hovered:{false,true}) {
                            auto center=DuelView::HandPosition(player,count,j,hovered);
                            auto r=bounds(center-core::vector3df(.375f,.54f,0),center+core::vector3df(.375f,.54f,0));
                            check(r.UpperLeftCorner.X>306 && r.LowerRightCorner.X<1024
                                && r.UpperLeftCorner.Y>DuelView::HudBottom && r.LowerRightCorner.Y<DuelView::ChatTop,"Both complete hands and outlines stay clear of HUD/chat");
                            check(!phases.isRectCollided(r),"Phase controls do not cover hand cards");
                            if(!hovered) for(int k=0;k<5;++k) {
                                auto* zone=matManager.vFieldSzone[player][k][rule];
                                check(!r.isRectCollided(bounds(zone[0].Pos,zone[3].Pos)),"Resting hand cards do not overlap spell rows");
                            }
                        }
                    }
                }
            }
            for(int player=0;player<2;++player) for(auto* zone:{matManager.vFieldDeck[player],matManager.vFieldExtra[player]}) {
                auto at=view.Project((zone[0].Pos+zone[3].Pos)*.5f+core::vector3df(0,.62f,0));
                float halfWidth=24.f*(view.Project({1,0,0}).X-view.Project({0,0,0}).X)/49.54f;
                check(!phases.isRectCollided({at.X-halfWidth,at.Y-7,at.X+halfWidth,at.Y+8}),"Phase controls do not cover deck count labels");
            }
            if(viewport==core::dimension2du(1024,640)) {
                auto card=bounds({-.35f,-.5f,0},{.35f,.5f,0});
                check(card.getWidth()>45 && card.getHeight()>65,"Cards are at least thirty percent larger at default resolution");
                check(bounds({-1,-4.05f,0},{8.9f,4.05f,0}).getWidth()>640,"Board uses more than 640 pixels of duel width");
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
