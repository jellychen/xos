/** The selected Dashboard frame in Figma contains a flattened export. Rebuild its data
 *  with views, using only the original portraits, brand and small icons as a sprite atlas. */
#include "boards.h"
#include "ui/renderer/image-asset.h"
#include "include/core/SkImage.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace XOS::UI::Sample {
namespace {
constexpr SkColor panel = 0xFF1A1B1E, bg = 0xFF101113, hair = 0xFF2C2E33;
constexpr SkColor ink = 0xFFC1C2C5, dim = 0xFF909296, quiet = 0xFF5C5F66;
constexpr SkColor violet = 0xFF716CFF, green = 0xFF0CA16C;

Group Card(const Group& p, float x, float y, float w, float h, float radius = 12) {
    auto card = Add(p,x,y,w,h,panel,radius);
    card->SetBorder(1,hair);
    card->SetClipToOutline(true);
    return card;
}

using Picture = sk_sp<SkImage>;
void Sprite(const Group& p, const Picture& sheet, int x, int y, int w, int h, int tx, int ty) {
    auto icon = Add<CanvasView>(p,tx,ty,w,h);
    icon->SetLayerCachingEnabled(false);
    icon->SetDrawHandler([sheet,src=SkRect::MakeXYWH(x,y,w,h)](SkCanvas& c,const SkRect& r) {
        c.drawImageRect(sheet,src,r,SkSamplingOptions(SkFilterMode::kLinear),nullptr,
                        SkCanvas::kStrict_SrcRectConstraint);
    });
}

Group Action(const Group& p,int x,int y,int w,std::string_view label) {
    auto chip = Add(p,x,y,w,32,bg,12);
    chip->SetBorder(1,violet);
    Text(chip,0,0,w,32,label,14,violet,true,true);
    return chip;
}

void Chart(const Group& p,int index) {
    auto chart = Add<CanvasView>(p,1,64,190,77);
    chart->SetLayerCachingEnabled(false);
    chart->SetDrawHandler([index](SkCanvas& c, const SkRect&) {
        SkPaint pen;
        pen.setAntiAlias(true);
        if (index == 1) {
            constexpr int bar[]{39,55,20,11,16,44,50,32,26,5,23,52,41,44,55,47,32,26,39,41};
            for (int i=0;i<20;++i) {
                pen.setColor(i==19?violet:hair);
                c.drawRoundRect(SkRect::MakeXYWH(16+i*7.55f,77-bar[i],5.6f,bar[i]),1.5f,1.5f,pen);
            }
            return;
        }
        SkPathBuilder line;
        line.moveTo(0,60).cubicTo(24,60,17,36,40,36).cubicTo(54,36,56,11,74,11)
            .cubicTo(93,11,94,5,111,5).cubicTo(131,5,130,57,147,57)
            .cubicTo(163,57,163,26,181,26).cubicTo(185,26,188,23,191,21);
        pen.setColor(index==0 ? violet : 0xFF20D995);
        pen.setStrokeWidth(1.4f);
        pen.setStyle(SkPaint::kStroke_Style);
        c.drawPath(line.snapshot(),pen);
        line.lineTo(191,77).lineTo(0,77).close();
        pen.setColor(index==0 ? 0x18120F30 : 0x20001A13);
        pen.setStyle(SkPaint::kFill_Style);
        c.drawPath(line.detach(),pen);
    });
}

void Calendar(const Group& p,const Picture& sheet) {
    Sprite(p,sheet,971,258,24,25,971,258);
    Text(p,1003,257,132,26,"Calendar",16,ink,true);
    auto filter = Action(p,1153,258,167,"      Manage Widgets");
    Sprite(filter,sheet,1164,264,22,21,11,6);
    auto cal = Card(p,971,306,349,695);
    const auto title = Text(cal,84,15,174,32,"July 2025",17,ink);
    auto today = Action(cal,271,16,66,"Today");
    today->SetBackground(panel);
    today->SetBorder(1,hair);
    Sprite(cal,sheet,1002,329,42,18,31,23);
    auto state = std::make_shared<int>(6);
    auto refresh = [state,title](int delta) {
        constexpr const char* months[]{"January","February","March","April","May","June",
                                       "July","August","September","October","November","December"};
        *state = delta == 0 ? 6 : std::clamp(*state+delta,-1200,1200);
        auto m = (*state+1200)%12;
        title->SetText(std::string(months[m])+" "+std::to_string(2025+(*state-m)/12));
    };
    Click(Add(cal,22,12,30,40),[refresh]{ refresh(-1); });
    Click(Add(cal,51,12,30,40),[refresh]{ refresh(1); });
    Click(today,[refresh]{refresh(0);});
    auto selected = Add(cal,23,101,32,32,violet,16);
    constexpr const char* days[]{"SUN","MON","TUE","WED","THU","FRI","SAT"};
    auto labels = std::make_shared<std::array<std::weak_ptr<Label>,7>>();
    for (int i=0; i<7; ++i) {
        float x = 16+i*46.5f;
        Text(cal,x,81,46,20,days[i],10,i ? quiet:violet,true,true);
        auto day=Text(cal,x,100,46,34,std::to_string(i+1),20,i?quiet:SK_ColorWHITE,false,true);
        (*labels)[i] = day;
        Click(day,[selected,labels,i] {
            for (int d=0;d<7;++d) if (auto target=(*labels)[d].lock())
                target->SetTextColor(d==i?SK_ColorWHITE:quiet);
            selected->MoveTo(i*46.5f,0,150);
        });
    }
    const auto times = Add(cal,0,151,349,530);
    auto grid = Add<CanvasView>(times,0,0,349,530);
    grid->SetLayerCachingEnabled(false);
    grid->SetDrawHandler([](SkCanvas& c,const SkRect&) {
        SkPaint pen;
        c.save();
        c.clipRect(SkRect::MakeXYWH(54,0,275,128));
        pen.setColor(0xFF17181B);
        pen.setStrokeWidth(8);
        for(int x=-90;x<340;x+=17) c.drawLine(x,0,x+128,128,pen);
        c.restore();
        pen.setStrokeWidth(1);
        for (int i=0;i<9;++i) {
            pen.setColor(hair);
            for (int x=i?48:4;x<348;x+=6) c.drawLine(x,i*63.6f+.5f,x+3,i*63.6f+.5f,pen);
        }
        pen.setColor(0xFFF83C3C);
        pen.setAntiAlias(true);
        c.drawCircle(54,128,6,pen);
        for (int x=54;x<329;x+=8) c.drawLine(x,128,x+5,128,pen);
    });
    constexpr const char* hours[]{"9 AM","10 AM","11 AM","12 AM","1 PM","2 PM","3 PM","4 PM"};
    for (int i=0;i<8;++i) Text(times,4,55+i*63.6f,38,18,hours[i],10,ink,false,true);
    auto event = Add(times,54,129,275,57,hair,4);
    Add(event,0,0,4,57,quiet)->SetCornerRadii({4,0,0,4});
    Text(event,7,4,200,16,"Design Process",12,ink);
    Text(event,7,20,200,16,"1st",12,ink,true);
    Text(event,7,37,200,12,"11:00 - 11:30",10,ink);
    auto shortEvent = Add(times,54,383,275,16,0xFF29294B,4);
    Add(shortEvent,0,0,4,16,0xFF46448A)->SetCornerRadii({4,0,0,4});
    Text(shortEvent,12,0,160,16,"Design Process",10,ink);
    Click(filter,[times,expanded=true]() mutable { expanded=!expanded; times->SetVisible(expanded); });
}

void Meetings(const Group& col,const Picture& sheet,bool rooms) {
    const int y = rooms ? 720 : 472;
    Sprite(col,sheet,266,y+4,24,24,0,y+4);
    Text(col,31,y,258,32,rooms?"Rooms":"Upcoming Meetings",16,ink,true);
    if (rooms) {
        Sprite(col,sheet,687,724,24,24,421,y+4);
        Text(col,450,y,103,32,"Join Room",14,violet,true);
    }
    Action(col,rooms?555:506,y,rooms?126:175,rooms?"+   New Room":"+   Schedule Meeting");
    auto row = Add(col,0,y+48,845,152);
    for (int i=0;i<3;++i) {
        auto item=Card(row,i*285,0,273,152);
        Text(item,12,11,163,26,"Design Process",16,ink,true);
        Text(item,12,38,160,16,rooms?"/name":"Thr, Sep 13, 2025",12,dim);
        if (!rooms) Text(item,12,54,165,16,"12:45am - 12:15am",12,dim);
        const int width = i==0 ? 42 : (rooms && i==1 ? 62 : 106);
        auto status = Text(item,261-width,14,width,20,
            i==0 ? "LIVE" : (i==2 ? "CONFIRM NOW" : (rooms ? "OFFLINE":"START IN 5 MIN")),
            11.5f,SK_ColorWHITE,true,true);
        const auto priorColor = i==0 ? green:(i==2?violet:(rooms?0xFF25262B:0xFFFF5353));
        status->SetBackground(priorColor);
        status->SetCornerRadius(10);
        int base = rooms ? 72 : 88;
        Sprite(item,sheet,277,613,18,50,11,base+5);
        Text(item,36,base+7,94,18,"Non-Profit",12,dim);
        Text(item,36,base+35,94,18,"23’:02”",12,dim);
        Sprite(item,sheet,413,619,114,42,148,base+11);
        const auto priorText = std::string(status->GetText());
        Click(item,[status,priorText,priorColor,joined=false]() mutable {
            joined=!joined;
            status->SetText(joined?"IN":priorText);
            status->SetBackground(joined?violet:priorColor);
        });
    }
    auto marker = Add(col,311,y+216,26,8,violet,4);
    for (int i=0;i<2;++i) Add(col,345+i*16,y+216,8,8,quiet,4);
    auto move = [row,marker,offset=0]() mutable {
        offset = (offset+1)%3;
        row->Animate().X(-85.f*offset).Play(240);
        marker->MoveTo(offset*16,0);
    };
    Click(Add(col,300,y+206,84,26),move);
}

void Sidebar(const Group& root,const Picture& sheet) {
    Sprite(root,sheet,16,29,101,20,16,29);
    Sprite(root,sheet,200,27,24,24,200,27);
    auto workspace = Card(root,12,85,216,48,8);
    workspace->SetBackground(0xFF232429);
    Sprite(workspace,sheet,20,93,32,32,8,8);
    Sprite(workspace,sheet,201,99,17,20,189,14);
    Text(workspace,48,7,144,16,"Workspace",11,quiet);
    Text(workspace,48,24,144,16,"Lawyer",13,ink);
    for (int y : {148,548}) for(int i=16;i<224;i+=4) Add(root,i,y,2,1,hair);
    constexpr const char* links[]{"Dashboard","AI Advisor","Campaigns","User Quality",
                                   "Calendar","People","Services","Rooms","API","Settings","Logout"};
    for (int i=0;i<11;++i) {
        int y = i==10 ? 845 : 165+48*i+(i>=8 ? 8 : 0);
        auto item=Add(root,16,y,216,40,i?0:violet,8);
        Sprite(item,sheet,22,y+9,24,22,6,9);
        Text(item,36,0,160,40,links[i],13.5f,i?ink:SK_ColorWHITE,!i);
        if (!i) Sprite(item,sheet,207,176,14,18,191,11);
    }
    auto pro = Add(root,12,711,216,122,0xFF151D39,9);
    Text(pro,8,17,186,20,"Upgrade to Pro!",14,SK_ColorWHITE,true);
    Text(pro,8,40,192,17,"Unlock Premium Features and",10,SK_ColorWHITE);
    Text(pro,8,55,192,17,"Manage Unlimited projects",10,SK_ColorWHITE);
    auto upgrade=Text(pro,8,82,200,32,"Upgrade Now",12,SK_ColorWHITE,true,true);
    upgrade->SetCornerRadius(4);
    upgrade->SetBackground(violet);
    Sprite(pro,sheet,203,718,18,18,191,7);
    Click(Add(pro,186,0,30,30),[weak=pro->weak_from_this()] {
        if(auto p=weak.lock()) p->SetVisible(false);
    });
    auto people=Card(root,1344,105,64,822,8);
    for(int i=0; i<15; ++i) {
        int y = i*52+12+(i>=3 ? 12:0);
        Sprite(people,sheet,1356,105+y,40,40,12,y);
    }
}

void Profile(const Group& p) {
    auto box = Card(p,266,104,1054,130);
    Text(box,20,11,510,30,"Profile Status",18,ink,true);
    Text(box,20,43,760,22,"Expand your profile information and increase your chances of having a better virtual office",14,dim);
    Text(box,27,67,700,22,"•  Profile needs to be at least 80% completed",14,dim);
    Text(box,27,88,700,22,"•  You have to complete availability",14,dim);
    auto status = Add(box,787,12,255,106,0xFF192322,8);
    Text(status,16,17,155,36,"75%",29,ink,true);
    Text(status,16,70,155,20,"Completed",14,dim);
    auto ring=Add<CanvasView>(status,169,20,68,68);
    ring->SetLayerCachingEnabled(false);
    ring->SetDrawHandler([](SkCanvas& c,const SkRect&) {
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(16);
        paint.setColor(bg);
        c.drawCircle(34,34,23.5f,paint);
        paint.setColor(green);
        c.drawArc(SkRect::MakeXYWH(10.5f,10.5f,47,47),-90,310,false,paint);
    });
}

void Overview(const Group& col,const Picture& sheet) {
    Sprite(col,sheet,266,262,24,24,0,262);
    Text(col,32,258,260,32,"Overview",16,ink,true);
    constexpr const char* titles[]{"Daily Meetings","Booked Meetings","Monthly Income","Used Storage"};
    constexpr const char* values[]{"11h 1m","3","$350","1.3GB"};
    auto cards = Add(col,0,306,816,142);
    for(int i=0;i<4;++i) {
        auto card = Card(cards,i*208,0,192,142);
        Text(card,16,11,160,26,values[i],20,ink,true);
        Text(card,16,39,165,18,titles[i],11.5f,dim);
        if (i!=3) Chart(card,i);
        else {
            for (int j=0;j<2;++j) {
                Add(card,16,90+j*24,8,8,j?0xFF24262F:0xFF303D69,4);
                Text(card,31,84+j*24,66,20,j?"All":"Used",12,ink);
            }
            auto dial=Add<CanvasView>(card,104,58,72,72);
            dial->SetDrawHandler([](SkCanvas& c,const SkRect&) {
                SkPaint pen;
                pen.setAntiAlias(true);
                pen.setStyle(SkPaint::kStroke_Style);
                pen.setStrokeWidth(8);
                pen.setColor(0xFF282B35);
                c.drawCircle(36,36,30,pen);
                pen.setColor(violet);
                c.drawArc(SkRect::MakeXYWH(6,6,60,60),-90,94,false,pen);
            });
            Text(card,105,80,70,26,"1.3/5",13,ink,false,true);
        }
    }
    Click(cards,[weak=cards->weak_from_this(),shift=false]() mutable {
        if (auto panel=weak.lock()) {
            shift=!shift;
            panel->MoveTo(shift?-135:0,0,230);
        }
    });
}
}

Group Dashboard() {
    auto root=std::make_shared<ElementGroup>();
    root->SetSize({1440,900});
    root->SetBackground(panel);
    auto sheet = Detail::LoadRasterImage((assets / "aidea-0.png").string());
    if (!sheet) throw std::runtime_error("Missing AiDEA sprite source");
    auto surface = Card(root,242,8,1190,884,16);
    surface->SetBackground(bg);
    auto toolbar=Card(root,266,32,1142,48,8);
    Sprite(toolbar,sheet,281,41,71,30,15,9);
    Text(toolbar,96,8,264,32,"Dashboard",20,ink,true);
    for (int i=0; i<4;++i) Sprite(toolbar,sheet,1242+i*40,38,36,36,976+i*40,6);
    Profile(root);
    // Separate clipped viewports retain the partially visible next cards and calendar rows.
    auto content=Add(root,0,0,1440,891);
    auto col=Add(content,266,0,681,891);
    Overview(col,sheet);
    Meetings(col,sheet,false);
    Meetings(col,sheet,true);
    Calendar(content,sheet);
    Sidebar(root,sheet);
    return root;
}
}
