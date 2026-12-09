#ifndef YGO_DUEL_VIEW_H
#define YGO_DUEL_VIEW_H
#include <irrlicht.h>
#include "replay_view.h"
#include <algorithm>
#include <cmath>
namespace ygo {
// One orthographic transform for rendering, hit testing and all field labels.
// Reference coordinates match Game::Resize and the existing input normalization.
struct DuelView {
    irr::core::dimension2du viewport;
    irr::core::matrix4 projection, view;
    static constexpr int HudBottom=32, ChatTop=615;
    // Independent phase/actions rail; HUD rectangles are shared with layout tests.
    static irr::core::recti PhaseStrip() { return {936,258,1016,362}; }
    static irr::core::recti ActionButton(int index) { return {936,382+34*index,1016,410+34*index}; }
    static irr::core::recti PlayerHud(int player) { return player?irr::core::recti(706,0,1006,28):irr::core::recti(316,586,460,614); }
    bool replay=false;
    float pixelsPerUnit=1.f;
    explicit DuelView(irr::core::dimension2du size,bool replayMode=false,int duelRule=4):viewport(size),replay(replayMode) {
        float w=(float)std::max(1u,size.Width),h=(float)std::max(1u,size.Height);
        // Reserve a separate right action rail and left details panel.
        // One uniform scale keeps both rendering and picking in card proportions.
        float scale=std::min(w*620.f/1024.f/9.6f,h*580.f/640.f/8.9f);
        float cx=3.95f-(w*620.f/1024.f-w/2)/scale;
        float cy=(h*320.f/640.f-h/2)/scale;
        if(replay) {
            ReplayView layout(size);
            scale=std::max(.001f,std::min(layout.board.getWidth()/(duelRule>=4?ReplayView::BoardWidth:8.f),layout.board.getHeight()/ReplayView::BoardHeight));
            cx=3.95f-(layout.board.getCenter().X-w/2)/scale;
            cy=-(layout.board.getCenter().Y-h/2)/scale;
        }
        pixelsPerUnit=scale;
        projection.buildProjectionMatrixOrthoLH(w/scale,h/scale,1.f,100.f);
        view.buildCameraLookAtMatrixLH({cx,cy,30.f},{cx,cy,0.f},{0,-1,0});
    }
    irr::core::vector2df Project(irr::core::vector3df world) const {
        float v[4]={world.X,world.Y,world.Z,1.f};
        (projection*view).multiplyWith1x4Matrix(v);
        return {(v[0]/v[3]+1.f)*512.f,(1.f-v[1]/v[3])*320.f};
    }
    irr::core::vector3df BoardPoint(float x,float y) const {
        irr::core::matrix4 inverse; (projection*view).getInverse(inverse);
        float a[4]={x/512.f-1.f,1.f-y/320.f,0,1},b[4]={a[0],a[1],1,1};
        inverse.multiplyWith1x4Matrix(a);inverse.multiplyWith1x4Matrix(b);
        irr::core::vector3df start(a[0]/a[3],a[1]/a[3],a[2]/a[3]);
        irr::core::vector3df end(b[0]/b[3],b[1]/b[3],b[2]/b[3]);
        return start+(end-start)*(-start.Z/(end.Z-start.Z));
    }
    static irr::core::vector3df HandPosition(int player,int count,int sequence,bool hovered=false) {
        float x=count<=6?(5.5f-0.8f*count)/2+1.55f+sequence*0.8f:1.9f+sequence*4.f/std::max(1,count-1);
        if(player) x=7.8f-x;
        return {x,(player?-1.f:1.f)*(hovered?3.67f:3.85f),hovered?0.8f:0.5f+sequence*0.001f};
    }
    // Highest sequence is drawn last; test it first in overlapping large hands.
    int HitHand(float x,float y,int player,int count,int hovered=-1) const {
        if(replay) return ReplayView(viewport).Hit(player?ReplayStrip::OpponentHand:ReplayStrip::SelfHand,count,
            x*viewport.Width/1024.f,y*viewport.Height/640.f,hovered);
        for(int pass=0;pass<2;++pass) for(int i=count-1;i>=0;--i) {
            if((pass==0)!=(i==hovered)) continue;
            auto p=HandPosition(player,count,i,i==hovered);
            auto a=Project(p+irr::core::vector3df(-.35f,-.5f,0));
            auto b=Project(p+irr::core::vector3df(.35f,.5f,0));
            if(x>=a.X && x<=b.X && y>=a.Y && y<=b.Y) return i;
        }
        return -1;
    }
};
}
#endif
