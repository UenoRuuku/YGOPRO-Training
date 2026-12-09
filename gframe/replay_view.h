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
    static constexpr float BoardWidth=5.8f,BoardHeight=6.7f;
    irr::core::recti board, info, image, details, controls, status, hud[2], counters[2], hands[2], piles[2];
    explicit ReplayView(irr::core::dimension2du size):viewport(size),portrait(size.Height>size.Width) {
        float w=(float)std::max(1u,size.Width),h=(float)std::max(1u,size.Height);
        auto r=[&](float a,float b,float c,float d) {return irr::core::recti((int)std::lround(a*w),(int)std::lround(b*h),(int)std::lround(c*w),(int)std::lround(d*h));};
        if(portrait) {
            // Keep the two reference columns narrow; the field receives most of the width.
            board=r(.012f,.25f,.788f,.725f);
            hands[1]=r(.012f,.055f,.788f,.19f);hands[0]=r(.012f,.765f,.788f,.93f);
            hud[1]=r(.012f,.015f,.788f,.05f);hud[0]=r(.012f,.94f,.788f,.972f);
            counters[1]=r(.012f,.20f,.788f,.223f);counters[0]=r(.012f,.735f,.788f,.758f);
            status=r(.012f,.225f,.788f,.245f);
            piles[0]=r(.804f,.025f,.891f,.965f);piles[1]=r(.904f,.025f,.991f,.965f);
            controls=r(.012f,.98f,.991f,.998f);
        } else {
            info=r(.008f,.015f,.145f,.985f);image=r(.008f,.015f,.145f,.36f);details=r(.008f,.375f,.145f,.985f);
            // Large upright hands flank the field instead of consuming its top and bottom.
            board=r(.26f,.12f,.705f,.93f);
            hands[0]=r(.155f,.075f,.25f,.955f);hands[1]=r(.715f,.075f,.817f,.955f);
            hud[1]=r(.26f,.008f,.705f,.045f);hud[0]=r(.26f,.965f,.705f,.998f);
            counters[1]=r(.26f,.05f,.705f,.073f);counters[0]=r(.26f,.935f,.705f,.958f);
            status=r(.26f,.078f,.705f,.108f);
            piles[0]=r(.83f,.025f,.992f,.455f);piles[1]=r(.83f,.485f,.992f,.915f);
            controls=r(.83f,.94f,.992f,.99f);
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
    irr::core::recti Counter(int player,int index) const {
        auto area=counters[player];int count=player?4:2;
        int left=area.UpperLeftCorner.X+area.getWidth()*index/count;
        int right=area.UpperLeftCorner.X+area.getWidth()*(index+1)/count;
        return {left,area.UpperLeftCorner.Y,right,area.LowerRightCorner.Y};
    }
    int HeaderHeight() const { return std::max(18,std::min(32,(int)(viewport.Height*.035f))); }
    irr::core::rectf Card(ReplayStrip kind,int count,int sequence,bool hovered=false) const {
        auto outer=Area(kind);bool pile=kind==ReplayStrip::Grave||kind==ReplayStrip::Banished;
        float pad=std::max(3.f,std::min(8.f,outer.getWidth()*.08f));
        irr::core::rectf area((float)outer.UpperLeftCorner.X+pad,(float)outer.UpperLeftCorner.Y+pad+((pile||!portrait)?HeaderHeight():0),
                             (float)outer.LowerRightCorner.X-pad,(float)outer.LowerRightCorner.Y-pad);
        float height=std::max(1.f,std::min(area.getHeight()-4.f,area.getWidth()/.7f)),width=height*.7f;
        if((pile && portrait)||(!pile && !portrait)) {
            float step=count>1?std::max(0.f,std::min(height+6.f,(area.getHeight()-height)/std::max(1,count-1))):0.f;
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
