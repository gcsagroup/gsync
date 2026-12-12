#pragma once
// 密码库操作共用的矢量图标。按控件中心和当前 DPI 绘制，按钮名称由原生控件提供。
#include "window_controls.hpp"

namespace pb::ui {
enum class PasswordIcon { add, edit, more, openLink, copy, done, lock, dice, refresh };

inline void drawPasswordIcon(HDC dc,RECT r,const Fonts& f,PasswordIcon icon,COLORREF tone) {
    Gdiplus::Graphics g(dc);
    shapes::configure(g);
    g.TranslateTransform((r.left+r.right)/2.f,(r.top+r.bottom)/2.f);
    g.ScaleTransform(f.dpi/96.f,f.dpi/96.f);
    Gdiplus::Pen pen(shapes::color(tone),1.65f);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    Gdiplus::SolidBrush solid(shapes::color(tone));
    auto line=[&](float x,float y,float u,float v){g.DrawLine(&pen,x,y,u,v);};
    auto dot=[&](float x,float y){g.FillEllipse(&solid,x-1.35f,y-1.35f,2.7f,2.7f);};
    switch (icon) {
    case PasswordIcon::add:
        line(-7,0,7,0); line(0,-7,0,7);
        break;
    case PasswordIcon::edit: {
        const Gdiplus::PointF outline[]{{-7,7},{-6,2},{3.8f,-7.8f},{7.8f,-3.8f},{-2,6}};
        g.DrawPolygon(&pen,outline,5);
        line(2,-6,6,-2);
        break;
    }
    case PasswordIcon::more:
        dot(-6,0); dot(0,0); dot(6,0);
        break;
    case PasswordIcon::openLink: {
        const Gdiplus::PointF corner[]{{0,-5},{-6,-5},{-6,7},{6,7},{6,1}};
        g.DrawLines(&pen,corner,5);
        line(0,0,7,-7); line(2,-7,7,-7); line(7,-7,7,-2);
        break;
    }
    case PasswordIcon::copy:
        g.DrawRectangle(&pen,-3.f,-3.f,10.f,11.f);
        line(-6,4,-7,4); line(-7,4,-7,-7); line(-7,-7,3,-7);
        break;
    case PasswordIcon::done:
        line(-7,0,-2,5); line(-2,5,7,-5);
        break;
    case PasswordIcon::lock:
        g.DrawArc(&pen,-4,-8,8,8,180,180);
        line(-4,-4,-4,-1); line(4,-4,4,-1);
        g.DrawRectangle(&pen,-6,-1,12,9);
        break;
    case PasswordIcon::dice:
        g.DrawRectangle(&pen,-7.5f,-7.5f,15.f,15.f);
        dot(-4,-4); dot(4,-4); dot(0,0); dot(-4,4); dot(4,4);
        break;
    case PasswordIcon::refresh:
        g.DrawArc(&pen,-6,-6,12,12,35,275);
        line(5,-7,5,-2); line(5,-2,0,-2);
        break;
    }
}
}
