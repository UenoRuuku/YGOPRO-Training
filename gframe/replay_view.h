#ifndef YGO_REPLAY_VIEW_H
#define YGO_REPLAY_VIEW_H
#include <irrlicht.h>
#include <algorithm>
#include <cmath>
namespace ygo {
enum class ReplayStrip { SelfHand, OpponentHand, Grave, Banished };
// Pixel layout shared by the camera, card transforms, labels and hit testing.
struct ReplayView {
    irr::core::dimension2du viewport;
    bool portrait;
    irr::core::recti board, info, image, details, controls, hud[2], hands[2], piles[2];
    explicit ReplayView(irr::core::dimension2du size):viewport(size),portrait(size.Height>size.Width) {
        float w=(float)std::max(1u,size.Width),h=(float)std::max(1u,size.Height);
        auto r=[&](float a,float b,float c,float d) {return irr::core::recti((int)std::lround(a*w),(int)std::lround(b*h),(int)std::lround(c*w),(int)std::lround(d*h));};
        if(portrait) {
            board=r(.02f,.22f,.68f,.71f);
            hands[1]=r(.02f,.075f,.68f,.205f);hands[0]=r(.02f,.775f,.68f,.935f);
            hud[1]=r(.02f,.025f,.68f,.065f);hud[0]=r(.02f,.725f,.68f,.765f);
            piles[0]=r(.705f,.025f,.835f,.925f);piles[1]=r(.85f,.025f,.98f,.925f);
            controls=r(.02f,.95f,.98f,.99f);
        } else {
            info=r(.008f,.015f,.19f,.985f);image=r(.008f,.015f,.19f,.43f);details=r(.008f,.445f,.19f,.985f);
            board=r(.205f,.21f,.735f,.765f);
            hands[1]=r(.205f,.07f,.735f,.195f);hands[0]=r(.205f,.785f,.735f,.94f);
            hud[1]=r(.205f,.015f,.735f,.055f);hud[0]=r(.205f,.955f,.735f,.99f);
            piles[0]=r(.755f,.065f,.99f,.465f);piles[1]=r(.755f,.50f,.99f,.90f);
            controls=r(.755f,.93f,.99f,.99f);
        }
    }
    irr::core::recti Reference(irr::core::recti r) const {
        return {(int)std::lround(r.UpperLeftCorner.X*1024.f/std::max(1u,viewport.Width)),(int)std::lround(r.UpperLeftCorner.Y*640.f/std::max(1u,viewport.Height)),
                (int)std::lround(r.LowerRightCorner.X*1024.f/std::max(1u,viewport.Width)),(int)std::lround(r.LowerRightCorner.Y*640.f/std::max(1u,viewport.Height))};
    }
    irr::core::recti Area(ReplayStrip kind) const {
        if(kind==ReplayStrip::SelfHand) return hands[0];
        if(kind==ReplayStrip::OpponentHand) return hands[1];
        return piles[kind==ReplayStrip::Banished?1:0];
    }
    int HeaderHeight() const { return std::max(18,std::min(32,(int)(viewport.Height*.035f))); }
    irr::core::rectf Card(ReplayStrip kind,int count,int sequence,bool hovered=false) const {
        auto outer=Area(kind);bool pile=kind==ReplayStrip::Grave||kind==ReplayStrip::Banished;
        float pad=std::max(3.f,std::min(8.f,outer.getWidth()*.08f));
        irr::core::rectf area((float)outer.UpperLeftCorner.X+pad,(float)outer.UpperLeftCorner.Y+pad+(pile?HeaderHeight():0),
                             (float)outer.LowerRightCorner.X-pad,(float)outer.LowerRightCorner.Y-pad);
        float height=std::max(1.f,std::min(area.getHeight()-4.f,area.getWidth()/.7f)),width=height*.7f;
        if(pile && portrait) {
            float step=count>1?std::min(height+6.f,(area.getHeight()-height)/std::max(1,count-1)):0.f;
            float x=area.UpperLeftCorner.X+(area.getWidth()-width)*.5f-(hovered?pad*.5f:0.f);
            float y=area.UpperLeftCorner.Y+sequence*step;
            return {x,y,x+width,y+height};
        }
        if(pile) {height=std::min(height,viewport.Height*.22f);width=height*.7f;}
        float step=count>1?std::min(width+6.f,(area.getWidth()-width)/std::max(1,count-1)):0.f;
        float span=width+step*std::max(0,count-1);
        float x=area.UpperLeftCorner.X+(area.getWidth()-span)*.5f+sequence*step;
        float y=area.UpperLeftCorner.Y+(area.getHeight()-height)*.5f-(hovered?std::min(4.f,pad*.5f):0.f);
        return {x,y,x+width,y+height};
    }
    int Hit(ReplayStrip kind,int count,float x,float y,int hovered=-1) const {
        // Raised cards leave an exposed edge for adjacent overlapping cards.
        if(hovered>=0 && hovered<count && Card(kind,count,hovered,true).isPointInside({x,y})) return hovered;
        for(int i=count-1;i>=0;--i) if(i!=hovered && Card(kind,count,i).isPointInside({x,y})) return i;
        return -1;
    }
    irr::core::recti Control(int index) const {
        int gap=std::max(2,controls.getWidth()/100),width=(controls.getWidth()-4*gap)/5;
        int x=controls.UpperLeftCorner.X+index*(width+gap);
        return {x,controls.UpperLeftCorner.Y,x+width,controls.LowerRightCorner.Y};
    }
};
}
#endif
