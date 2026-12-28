/** A small print editor with a single command scope for menus, tools and keys. */
#include "command-specimen.h"
#include "ui/intl/localization-manager.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"

namespace XOS::UI::Sample {
namespace {
struct Palette {
    const char* name;
    const char* chinese;
    SkColor paper, ink, sky, sun, light;
};
constexpr Palette palettes[] = {
    {"Riviera", "蔚蓝海岸", 0xfff9e8cd,0xff122c52,0xff2762ce,0xffed623f,0xfffdf6e7},
    {"Oasis", "沙洲", 0xffffdfb8,0xff284346,0xff498b87,0xffce4828,0xfffff4dd},
    {"Nocturne", "夜曲", 0xff262344,0xff100f27,0xff6265cf,0xfff2ac65,0xffd0c9fd}
};
struct Print { int tint=0, birds=2; };
}

struct Poster {
    const bool zh = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
    Print print;
    bool guides = false;
    std::weak_ptr<CanvasView> canvas;
    std::weak_ptr<Label> caption;

    bool Update(Print next) {
        print = next;
        const auto& palette=palettes[print.tint];
        if(auto label=caption.lock()) {
            label->SetText(std::string(zh ? palette.chinese : palette.name) + "     ·     " +
                std::to_string(print.birds) + (zh ? " 只飞鸟" : print.birds==1 ? " bird" : " birds"));
        }
        if(auto art=canvas.lock()) art->RequestDraw();
        return true;
    }

    void Draw(SkCanvas& canvas, const SkRect& bounds) const {
        if (bounds.isEmpty()) return;
        const auto& c = palettes[print.tint];
        SkAutoCanvasRestore restore(&canvas,true);
        canvas.save();
        canvas.clipRRect(SkRRect::MakeRectXY(bounds,8,8),true);
        canvas.drawColor(c.paper);
        const float factor = bounds.height()/200.f;
        canvas.translate(bounds.centerX()-280*factor,bounds.top());
        canvas.scale(factor,factor);
        SkPaint p;
        p.setAntiAlias(true);
        auto rect = [&](float x,float y,float w,float h,SkColor color){
            p.setColor(color);
            canvas.drawRect(SkRect::MakeXYWH(x,y,w,h),p);
        };
        auto dot = [&](float x,float y,float r,SkColor color){
            p.setColor(color);
            canvas.drawCircle(x,y,r,p);
        };
        // A risograph seascape with a bridge, the setting sun and migrating birds.
        dot(353,94,60,c.sun);
        rect(-1000,117,2600,86,c.sky);
        for(int i=0;i<8;++i) {
            const float radius = 51-i*5;
            rect(353-radius,119+i*6,radius*2,4-i*.4f,c.sun);
        }
        for (int i=0;i<13;++i) {
            rect(386+i*3,125+6*i,210,1.3f,c.light);
            rect(58,125+6*i,258-i*3,1.3f,c.light);
        }
        dot(568,270,184,c.ink);
        dot(46,248,131,c.ink);
        rect(-500,60,700,152,c.ink);
        rect(200,60,54,152,c.ink);
        for (int i=0;i<4;++i) {
            const float x = 25+63*i;
            dot(x,111,24,c.paper);
            rect(x-24,111,48,6,c.paper);
            rect(x-24,117,48,93,c.sky);
            for(int n=0;n<6;++n) rect(x-24,126+n*9,48,2,c.ink);
        }
        rect(-500,50,754,4,c.ink);
        for(int i=0;i<16;++i) rect(i*16,54,2,6,c.ink);
        constexpr SkPoint birds[]={{249,27},{273,36},{297,19},{442,52},{459,35},{476,48},{164,25},{186,15}};
        for (int i=0;i<print.birds;++i) {
            const auto [x,y]=birds[i];
            p.setStyle(SkPaint::kStroke_Style);
            p.setStrokeWidth(2.5f);
            p.setColor(c.ink);
            canvas.drawLine(x-8,y-3,x,y+1,p);
            canvas.drawLine(x,y+1,x+8,y-4,p);
        }
        canvas.restore();
        if (guides) {
            p.setStyle(SkPaint::kStroke_Style);
            p.setStrokeWidth(1);
            for(int i=1;i<=2;++i) {
                const float x=bounds.left()+bounds.width()*i/3;
                const float y=bounds.top()+bounds.height()*i/3;
                for(int t=0;t<2;++t) {
                    p.setColor(t ? 0xddffffff : 0x70000000);
                    canvas.drawLine(x+t,bounds.top(),x+t,bounds.bottom(),p);
                    canvas.drawLine(bounds.left(),y+t,bounds.right(),y+t,p);
                }
            }
        }
    }
};

CommandDemo::CommandDemo() : poster_(std::make_shared<Poster>()) {
    const auto scene=poster_;
    const bool zh=scene->zh;
    const auto history=std::make_shared<CommandHistory>();
    auto undo=std::make_shared<Command>(zh?"撤销":"Undo",[history]{ history->Undo(); });
    auto redo=std::make_shared<Command>(zh?"重做":"Redo",[history]{ history->Redo(); });
    bindings_->AddCommand("undo",undo,Shortcut{'z'},"undo");
    bindings_->AddCommand("redo",redo,Shortcut{'z',true},"redo");
    auto change=[history,scene](Print next){
        const auto prev=scene->print;
        history->Execute("Print",[scene,next]{return scene->Update(next);},
                         [scene,prev]{return scene->Update(prev);});
    };
    auto add=std::make_shared<Command>(zh?"添飞鸟":"Add bird",[scene,change]{
        if(scene->print.birds<8) change({scene->print.tint,scene->print.birds+1});
    });
    bindings_->AddCommand("add",add,Shortcut{'b'},"plus");
    bindings_->AddCommand("palette",std::make_shared<Command>(zh?"换色":"Palette",[scene,change]{
        change({(scene->print.tint+1)%3,scene->print.birds});
    }),Shortcut{'p',true},"preview");
    auto guides=std::make_shared<Command>(zh?"参考线":"Guides",
        [scene,weak=std::weak_ptr(bindings_)]{
            scene->guides=!scene->guides;
            if(auto scope=weak.lock()) scope->FindCommand("guides")->SetChecked(scene->guides);
            if(auto art=scene->canvas.lock()) art->RequestDraw();
        });
    bindings_->AddCommand("guides",guides,Shortcut{'g'},"grid");
    bindings_->AddMenu("art",zh?"画面":"Artwork","add|palette");
    bindings_->AddMenu("edit",zh?"编辑":"Edit","undo|redo");
    bindings_->AddMenu("view",zh?"视图":"View","guides");
    auto sync=[weak=std::weak_ptr(history),scene,undo,redo,add]{
        if(auto h=weak.lock()) {
            undo->SetEnabled(h->CanUndo());
            redo->SetEnabled(h->CanRedo());
            add->SetEnabled(scene->print.birds<8);
        }
    };
    history_changes_=history->Observe(sync);
    sync();
}

void CommandDemo::Attach(ElementGroup& group) {
    auto art=std::static_pointer_cast<CanvasView>(group.FindViewById("poster"));
    poster_->canvas=art;
    poster_->caption=std::static_pointer_cast<Label>(group.FindViewById("caption"));
    art->SetAttribute("accessibility-label",poster_->zh ? "飞鸟与拱桥" : "Birds above a coastal viaduct");
    art->SetDrawHandler([scene=poster_](SkCanvas& canvas,const SkRect& bounds){scene->Draw(canvas,bounds);});
    poster_->Update(poster_->print);
}
}
