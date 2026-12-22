#include "smart_home_panel.h"
#include "esphome/components/smart_display/screen_input.h"
#include "esphome/core/hal.h"
#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <memory>
#include <cmath>
#include <cstdio>

namespace esphome::smart_home_panel {
namespace ui = tessera::ui;
using tessera::Font;
using tessera::Tone;
using tessera::CardColor;
constexpr int MAX_LIGHTS = 12;
constexpr int MAX_VISIBLE = MAX_LIGHTS;
constexpr uint32_t BULB = 0xF0335;

enum class State { UNKNOWN, OFF, ON };
struct Light {
  std::string option, entity, alias, name;
  State state = State::UNKNOWN;
  int pending = 0;
  State desired = State::UNKNOWN;
  std::string error;
};
using Lights = std::array<Light, MAX_LIGHTS>;
struct Selection { Lights lights{}; int count = 0; };

static std::string tr(SmartHomePanel *p, const char *key) { return p->text(key); }
static bool supported(const std::string &e) {
  return e.compare(0,6,"light.")==0 || e.compare(0,7,"switch.")==0;
}
static void position(lv_obj_t *o, int x, int y, int w, int h) {
  lv_obj_set_pos(o,x,y); lv_obj_set_size(o,std::max(1,w),std::max(1,h));
}
static void visible(lv_obj_t *o, bool on) {
  if(on) lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
// Use LVGL's anti-aliased circular arc for the glass dome. Only the short
// neck and the screw base are lines; no coarse polygon for the round head.
struct BulbOutline {
  lv_obj_t *dome{},*neck{},*foot{};
  std::array<lv_point_precise_t,4> neck_points{};
  std::array<lv_point_precise_t,2> base{};
  void make(lv_obj_t *p) {
    dome=lv_arc_create(p);neck=lv_line_create(p);foot=lv_line_create(p);
    lv_obj_remove_style_all(dome);
    lv_obj_remove_flag(dome,LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(dome,0);
    lv_arc_set_bg_angles(dome,135,45);
    lv_obj_set_style_arc_opa(dome,LV_OPA_COVER,LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(dome,true,LV_PART_MAIN);
    lv_obj_set_style_arc_opa(dome,LV_OPA_TRANSP,LV_PART_INDICATOR);
    for(auto *o:{neck,foot}){
      lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_style_line_rounded(o,true,0);
    }
    show(false);
  }
  void show(bool on){visible(dome,on);visible(neck,on);visible(foot,on);}
  void draw(int x,int y,int w,int h,lv_color_t color) {
    const int side=std::max(1,std::min(w,h)),stroke=std::max(1,side/12);
    const int left=x+(w-side)/2,top=y+(h-side)/2;
    const int head=std::max(2,side*3/4),dx=(side-head)/2,dy=std::max(1,side/24);
    const int cx=dx+head/2,cy=dy+head/2;
    const int q=std::max(1,((head-stroke)*707+1000)/2000);
    const int stem=std::max(1,side/6),neck_y=side*18/24,base_y=side*21/24;
    auto pt=[](int a,int b){return lv_point_precise_t{(lv_value_precise_t)a,(lv_value_precise_t)b};};
    neck_points={pt(cx-q,cy+q),pt(cx-stem,neck_y),pt(cx+stem,neck_y),pt(cx+q,cy+q)};
    base={pt(cx-stem,base_y),pt(cx+stem,base_y)};
    position(dome,left+dx,top+dy,head,head);
    lv_obj_set_style_arc_width(dome,stroke,LV_PART_MAIN);
    lv_obj_set_style_arc_color(dome,color,LV_PART_MAIN);
    lv_line_set_points(neck,neck_points.data(),neck_points.size());
    lv_line_set_points(foot,base.data(),base.size());
    for(auto *o:{neck,foot}){
      position(o,left,top,side,side);
      lv_obj_set_style_line_width(o,stroke,0);
      lv_obj_set_style_line_color(o,color,0);
    }
    show(true);
  }
};
static lv_color_t bulb_color(bool lit,bool problem) {
  return problem?ui::tone_color(Tone::ALERT,theme::INK):lit?ui::tone_color(Tone::BUSY,theme::INK):ui::color(theme::INK_SOFT);
}
static lv_color_t bulb_disc(bool lit,bool problem,lv_color_t hue) {
  return lit||problem?lv_color_mix(hue,ui::color(theme::TRACK),lit?150:75):ui::color(theme::TRACK);
}
static lv_obj_t *label(lv_obj_t *p, Font f, bool center=true) {
  auto *o=ui::label(p,f,theme::INK);
  lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(o,center?LV_TEXT_ALIGN_CENTER:LV_TEXT_ALIGN_LEFT,0);
  return o;
}
static void write(lv_obj_t *o,const std::string &s,Font f,int x,int y,int w,int h,Tone t=Tone::NORMAL) {
  ui::set_font(o,f); ui::set_text(o,s); ui::set_tone(o,t,theme::INK); position(o,x,y,w,h);
}
static Font fit(const std::string &s,Font first,int w) {
  return ui::text_width(s,first)<=w ? first : Font::BODY;
}
static std::string fallback_name(const std::string &entity) {
  const size_t dot=entity.find('.');
  std::string s=dot==std::string::npos?entity:entity.substr(dot+1);
  std::replace(s.begin(),s.end(),'_',' ');
  return s;
}
static bool update(Selection &selection,JsonObjectConst data) {
  bool changed=false;
  for(int i=0;i<selection.count;i++) {
    auto &l=selection.lights[i];
    auto e=data["entities"][l.option.c_str()].as<JsonObjectConst>();
    std::string s=e["state"]|"";
    State st=s=="on"?State::ON:s=="off"?State::OFF:State::UNKNOWN;
    std::string nm=l.alias;
    if(nm.empty()) { nm=e["name"]|""; if(nm.empty()) nm=fallback_name(l.entity); }
    if(nm!=l.name || st!=l.state) changed=true;
    l.state=st; l.name=nm;
    if(l.pending && (st==l.desired || st==State::UNKNOWN)) {
      l.pending=0; changed=true;
    }
    if(st==l.desired && !l.error.empty()) { l.error.clear(); changed=true; }
  }
  return changed;
}
static int count_state(const Selection&s,State st){
  int n=0; for(int i=0;i<s.count;i++) if(s.lights[i].state==st) n++; return n;
}
static std::string summary(SmartHomePanel*p,const Selection&s) {
  if(!s.count) return tr(p,"select");
  return std::to_string(count_state(s,State::ON))+" / "+std::to_string(s.count)+" "+tr(p,"active");
}

// The card factory receives a copy of the specific tile the user tapped.
// It never reads settings from a different tile.
struct Shared { Selection selected; };

class LightingTile : public tessera::Tile {
 public:
  LightingTile(SmartHomePanel*p,Shared *shared):plugin(p),shared(shared){}
  ~LightingTile() override {
    if(touch_root && lv_obj_is_valid(touch_root))
      lv_obj_remove_event_cb_with_user_data(touch_root,touch_event,this);
  }
  void create(const tessera::TileContext&c) override {
    w=c.width;h=c.height;tile=c.tile;name=c.name;
    if(name.empty()) name=tr(plugin,"lighting");
    for(int i=1;i<=MAX_LIGHTS;i++) {
      std::string opt="light"+std::to_string(i),key="name"+std::to_string(i);
      std::string id=c.options[opt.c_str()]|"";
      if(!supported(id)) continue;
      bool duplicate=false;
      for(int j=0;j<selection.count;j++) if(selection.lights[j].entity==id) duplicate=true;
      if(duplicate) continue;
      auto &l=selection.lights[selection.count++];
      l.option=opt;l.entity=id;l.alias=c.options[key.c_str()]|"";
      l.name=l.alias.empty()?fallback_name(id):l.alias;
    }
    title=label(c.parent,Font::TITLE,false);disc=ui::block(c.parent,theme::TRACK);icon=label(disc,Font::ICON);
    value=label(c.parent,Font::BODY,false);outline.make(disc);
    draw();
    // Tessera 0.x exposes only short taps to plugin tiles. Listen on the
    // existing native tile, without replacing its normal touch handler.
    auto *root=lv_obj_get_parent(c.parent);
    if(root && lv_obj_has_flag(root,LV_OBJ_FLAG_CLICKABLE)) {
      touch_root=root;
      drift=std::max(4,ui::mm(2));
      lv_obj_add_event_cb(root,touch_event,LV_EVENT_ALL,this);
    }
  }
  void on_state(JsonObjectConst d) override { if(update(selection,d)) draw(); }
  void on_tick(uint32_t) override {
    bool changed=hold_dirty;hold_dirty=false;
    for(int i=0;i<selection.count;i++){
      auto&l=selection.lights[i];
      if(l.pending && --l.pending==0){l.error=tr(plugin,"timeout");changed=true;}
    }
    if(changed)draw();
  }
  void on_theme() override { draw(); }
  void on_tap() override {
    shared->selected=selection;
    tessera::open_card(plugin->plugin_id(),"lights","",tile,name.c_str());
  }
 private:
  static constexpr uint32_t HOLD_MS=1500;
  static void touch_event(lv_event_t *e) {
    auto *self=static_cast<LightingTile*>(lv_event_get_user_data(e));
    if(!self || lv_event_get_target(e)!=self->touch_root) return;
    const auto code=lv_event_get_code(e);
    if(code==LV_EVENT_DELETE){self->touch_root=nullptr;self->pressed=false;return;}
    if(code==LV_EVENT_PRESS_LOST || code==LV_EVENT_GESTURE || code==LV_EVENT_SCROLL_BEGIN){
      self->pressed=false;return;
    }
    if(code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING &&
       code!=LV_EVENT_LONG_PRESSED && code!=LV_EVENT_RELEASED) return;
    auto *input=lv_indev_active();
    if(!input || lv_indev_get_type(input)!=LV_INDEV_TYPE_POINTER){self->pressed=false;return;}
    lv_point_t at;
    lv_indev_get_point(input,&at);
    const bool inside=lv_obj_hit_test(self->touch_root,&at);
    const uint32_t now=esphome::millis();
    if(code==LV_EVENT_PRESSED){
      self->pressed=inside;self->long_seen=false;
      self->started=now;self->anchor=at;return;
    }
    if(!self->pressed)return;
    const int dx=at.x-self->anchor.x,dy=at.y-self->anchor.y;
    if(!inside || dx*dx+dy*dy>self->drift*self->drift ||
       screen_input::touch_guard.distance()>self->drift){
      self->pressed=false;return;
    }
    if(code==LV_EVENT_LONG_PRESSED){self->long_seen=true;return;}
    if(code!=LV_EVENT_RELEASED)return;
    self->pressed=false;
    // The native guard also rejects consumed contacts (swipes/layout
    // changes) and bounce. Never send while a finger is still down.
    if(!self->long_seen || now-self->started<HOLD_MS ||
       !screen_input::touch_guard.accept(now,500000+self->tile))return;
    self->all_off();
  }
  void all_off(){
    for(int i=0;i<selection.count;i++){
      auto &l=selection.lights[i];
      if(l.state!=State::ON || l.pending)continue;
      l.desired=State::OFF;l.error.clear();
      if(tessera::action(l.entity.compare(0,6,"light.")==0?"light.turn_off":"switch.turn_off",l.entity.c_str()))
        l.pending=6;
      else l.error=tr(plugin,"failed");
      hold_dirty=true;
    }
  }
  void draw(){
    const int on=count_state(selection,State::ON), unknown=count_state(selection,State::UNKNOWN);
    const bool lit=on>0,problem=!lit&&unknown>0;
    const Tone tone=problem?Tone::ALERT:Tone::NORMAL;
    auto hue=bulb_color(lit,problem);
    ui::set_card_color(CardColor::BLUE);
    const int p=std::max(2,ui::px(4)),g=std::max(2,ui::px(3)),b=ui::line_height(Font::BODY);
    const int ih=ui::line_height(Font::ICON),iw=ui::text_width(ui::icon(BULB),Font::ICON);
    const int iconw=std::max(ih,iw),width=std::max(1,w-2*p);
    std::string count=summary(plugin,selection);
    std::string status=tr(plugin,lit?"on":problem?"unknown":"off");
    bool pending=false,failed=false;
    for(int i=0;i<selection.count;i++){
      pending|=selection.lights[i].pending>0;
      failed|=!selection.lights[i].error.empty();
    }
    if(pending)status="…";
    else if(failed)status="! "+status;
    std::string text=selection.count?status+" · "+count:count;
    // A compact tile uses the same horizontal composition as the light detail cards.
    bool has_icon=ih<=h && width-iconw-g>=ui::text_width(name,Font::BODY);
    int left=p+(has_icon?iconw+g:0),tw=std::max(1,w-left-p);
    Font tf=fit(name,Font::TITLE,tw);
    int th=ui::line_height(tf);
    if(th+b+g>h) {tf=Font::BODY;th=b;}
    bool has_value=th+b+g<=h;
    int stack=th+(has_value?g+b:0),y=std::max(0,(h-stack)/2);
    visible(disc,has_icon);
    if(has_icon){
      position(disc,p,std::max(0,(h-iconw)/2),iconw,iconw);
      lv_obj_set_style_radius(disc,iconw/2,0);
      lv_obj_set_style_bg_color(disc,bulb_disc(lit,problem,hue),0);
      visible(icon,lit);
      if(lit){
        write(icon,ui::icon(BULB),Font::ICON,0,std::max(0,(iconw-ih)/2),iconw,ih);
        lv_obj_set_style_text_color(icon,hue,0);
        outline.show(false);
      }else outline.draw(0,0,iconw,iconw,hue);
    }
    if(selection.count&&ui::text_width(text,Font::BODY)>tw){
      text=(problem&&!pending&&!failed?"?":status)+" "+std::to_string(on)+"/"+std::to_string(selection.count);
    }
    write(title,name,tf,left,y,tw,th);
    visible(value,has_value);
    if(has_value)write(value,text,Font::BODY,left,y+th+g,tw,b,failed?Tone::ALERT:pending?Tone::ACCENT:tone);
  }
  SmartHomePanel*plugin;Shared *shared;Selection selection;std::string name;
  int w=0,h=0,tile=-1;lv_obj_t *title{},*disc{},*icon{},*value{};BulbOutline outline;
  lv_obj_t *touch_root{};
  lv_point_t anchor{};
  uint32_t started=0;
  int drift=4;
  bool pressed=false,long_seen=false,hold_dirty=false;
};

struct Rect {
  int x=0,y=0,w=0,h=0;
  bool contains(int px,int py)const{return px>=x && px<x+w && py>=y && py<y+h;}
};
struct Cell {
  lv_obj_t *bg{},*disc{},*icon{},*name{},*status{};
  Rect hit;
  BulbOutline outline;
  int index=-1;
  void make(lv_obj_t *p) {
    bg=ui::block(p,theme::TRACK); disc=ui::block(bg,theme::TRACK); icon=label(disc,Font::ICON);
    name=label(bg,Font::BODY,false);status=label(bg,Font::BODY,false);outline.make(disc);
    lv_obj_set_style_radius(bg,ui::px(9),0);
  }
};
struct Nav {
  lv_obj_t *bg{},*text{}; Rect hit;
  void make(lv_obj_t*p){bg=ui::block(p,theme::TRACK);text=label(bg,Font::BODY);}
};
class LightsCard : public tessera::Card {
 public:
  LightsCard(SmartHomePanel*p,Selection s):plugin(p),selection(std::move(s)){}
  void open(const tessera::CardContext&c) override {
    w=c.width;h=c.height;heading=label(c.parent,Font::BODY);
    for(auto &cell:cells)cell.make(c.parent);
    prev.make(c.parent);next.make(c.parent);pageLabel=label(c.parent,Font::BODY);
    draw();
  }
  void on_state(JsonObjectConst d) override { if(update(selection,d)) draw(); }
  void on_theme() override {draw();}
  void on_tick(uint32_t) override {
    bool changed=false;
    for(int i=0;i<selection.count;i++){
      auto&l=selection.lights[i];
      if(l.pending && --l.pending==0){l.error=tr(plugin,"timeout");changed=true;}
    }
    if(changed)draw();
  }
  bool on_back() override {
    if(page>0){page=0;draw();return true;} return false;
  }
  void on_tap() override {
    auto p=tessera::tap_point();
    if(p.x<0||p.y<0)return;
    if(page>0 && prev.hit.contains(p.x,p.y)){page--;draw();return;}
    if(page+1<pages && next.hit.contains(p.x,p.y)){page++;draw();return;}
    for(auto&c:cells){
      if(c.index<0||!c.hit.contains(p.x,p.y))continue;
      auto&l=selection.lights[c.index];
      if(l.state==State::UNKNOWN||l.pending)return;
      bool turn_on=l.state==State::OFF;
      const bool light=l.entity.compare(0,6,"light.")==0;
      const char*service=light?(turn_on?"light.turn_on":"light.turn_off"):(turn_on?"switch.turn_on":"switch.turn_off");
      l.desired=turn_on?State::ON:State::OFF;
      l.error.clear();
      if(tessera::action(service,l.entity.c_str())) l.pending=6;
      else l.error=tr(plugin,"failed");
      draw();return;
    }
  }
 private:
  void draw_cell(Cell&c,int index,Rect r,bool green){
    c.index=index;c.hit=r;visible(c.bg,true);
    const auto&l=selection.lights[index];
    const bool lit=l.state==State::ON,known=l.state!=State::UNKNOWN;
    const bool problem=!known||!l.error.empty();
    const Tone accent=problem?Tone::ALERT:l.pending?Tone::ACCENT:Tone::NORMAL;
    auto hue=bulb_color(lit,problem);
    position(c.bg,r.x,r.y,r.w,r.h);
    int pad=std::max(2,ui::px(4)),gap=std::max(2,ui::px(3)),b=ui::line_height(Font::BODY),ih=ui::line_height(Font::ICON);
    int iw=ui::text_width(ui::icon(BULB),Font::ICON);
    int ds=std::max(ih,iw)+2*std::max(1,ui::px(2));
    bool icon_fits=ds<=r.h-2*pad && r.w-ds-2*pad-gap>=ui::text_width("HWR",Font::BODY);
    int left=pad+(icon_fits?ds+gap:0),inner=std::max(1,r.w-left-pad);
    std::string state=!l.error.empty()?l.error:l.pending?tr(plugin,"waiting"):tr(plugin,lit?"on":known?"off":"unknown");
    int total=2*b+gap,y=std::max(0,(r.h-total)/2);
    // Use Tessera's native swatches, not another custom palette.
    // Only the icon changes with the actual state, as on the main screen.
    lv_obj_set_style_bg_color(c.bg,ui::card_color(green?CardColor::GREEN:CardColor::MINT),0);
    lv_obj_set_style_radius(c.bg,std::max(1,std::min(r.h/3,ui::px(18))),0);
    lv_obj_set_style_border_width(c.bg,0,0);
    visible(c.disc,icon_fits);
    if(icon_fits){
      position(c.disc,pad,(r.h-ds)/2,ds,ds);
      lv_obj_set_style_radius(c.disc,ds/2,0);
      lv_obj_set_style_bg_color(c.disc,bulb_disc(lit,problem,hue),0);
      visible(c.icon,lit);
      if(lit){
        write(c.icon,ui::icon(BULB),Font::ICON,0,std::max(0,(ds-ih)/2),ds,ih);
        lv_obj_set_style_text_color(c.icon,hue,0);
        c.outline.show(false);
      }else{
        c.outline.draw(0,std::max(0,(ds-ih)/2),ds,ih,hue);
      }
    }
    write(c.name,l.name,Font::BODY,left,y,inner,b);
    write(c.status,state,Font::BODY,left,y+b+gap,inner,b,accent);
    if(!problem&&!l.pending)ui::set_color(c.status,theme::INK_SOFT);
  }
  void draw_nav(Nav&n,Rect r,const std::string&s,bool enabled){
    n.hit=enabled?r:Rect{};
    position(n.bg,r.x,r.y,r.w,r.h);
    lv_obj_set_style_radius(n.bg,ui::px(7),0);
    ui::set_fill(n.bg,Tone::NORMAL,theme::TRACK);
    write(n.text,s,Font::BODY,0,std::max(0,(r.h-ui::line_height(Font::BODY))/2),r.w,ui::line_height(Font::BODY),enabled?Tone::ACCENT:Tone::NORMAL);
    if(!enabled)ui::set_color(n.text,theme::MUTED);
  }
  void draw(){
    const int g=std::max(2,ui::px(4)),b=ui::line_height(Font::BODY),hh=b;
    int navh=std::max(ui::mm(8),b+g);
    const int available=std::max(1,h-hh-g);
    // A horizontal icon needs no extra vertical line. Target 8 mm touch rows
    // with two readable text lines; cap the row height even for a short list.
    const int min_height=std::max(ui::mm(8),2*b+g+2*std::max(2,ui::px(4)));
    const int ideal_height=std::max(min_height,ui::mm(10));
    int cols=w>=ui::mm(43)?2:1;
    auto row_count=[&](int space){return std::max(1,std::min(MAX_VISIBLE/cols,(space+g)/(min_height+g)));};
    int rows=row_count(available),capacity=cols*rows;
    bool paginated=selection.count>capacity;
    if(paginated){rows=row_count(std::max(1,available-navh-g));capacity=cols*rows;}
    pages=std::max(1,(selection.count+capacity-1)/capacity);
    page=std::min(page,pages-1);
    std::string text=summary(plugin,selection);
    int unknown=count_state(selection,State::UNKNOWN);
    if(unknown) text+=" · "+std::to_string(unknown)+" "+tr(plugin,"missing");
    write(heading,text,Font::BODY,0,0,w,hh,unknown?Tone::ALERT:count_state(selection,State::ON)?Tone::BUSY:Tone::NORMAL);
    const int start=page*capacity,n=std::max(0,std::min(capacity,selection.count-start));
    // Reserve identical row height on every page, including a partial final page.
    int actual_rows=std::max(1,(std::min(capacity,selection.count)+cols-1)/cols);
    int area=std::max(1,available-(paginated?navh+g:0));
    int cellh=std::max(1,std::min(ideal_height,(area-(actual_rows-1)*g)/actual_rows));
    for(int i=0;i<MAX_VISIBLE;i++){
      auto&c=cells[i];
      if(i>=n){c.index=-1;c.hit={};visible(c.bg,false);continue;}
      int row=i/cols,col=i%cols;
      int cw=(w-(cols-1)*g)/cols;
      int left=col*(cw+g),width=col==cols-1?w-left:cw;
      draw_cell(c,start+i,{left,hh+g+row*(cellh+g),width,cellh},((start/cols+row+col)%2)==0);
    }
    visible(prev.bg,paginated);visible(next.bg,paginated);visible(pageLabel,paginated);
    if(paginated){
      int nw=(w-2*g)/3,y=h-navh;
      draw_nav(prev,{0,y,nw,navh},tr(plugin,"prev"),page>0);
      draw_nav(next,{w-nw,y,nw,navh},tr(plugin,"next"),page+1<pages);
      write(pageLabel,std::to_string(page+1)+" / "+std::to_string(pages),Font::BODY,nw+g,y+(navh-b)/2,w-2*nw-2*g,b);
    }else{prev.hit={};next.hit={};}
  }
  SmartHomePanel*plugin;Selection selection;std::array<Cell,MAX_VISIBLE> cells;
  Nav prev,next;lv_obj_t *heading{},*pageLabel{};int w=0,h=0,page=0,pages=1;
};
// Heating views, separate from the lighting logic.
// Shares the existing Tessera palette and geometry helpers, not lighting state.
constexpr int MAX_THERMOSTATS=12;
constexpr uint32_t THERMOMETER=0xF050F, FLAME=0xF0238;
enum class HeatState { UNKNOWN, OFF, IDLE, HEATING, OTHER };
struct Thermostat {
  std::string option,entity,alias,name,mode;
  HeatState state=HeatState::UNKNOWN;
  float current=NAN,target=NAN,min=NAN,max=NAN,step=NAN;
  int features=-1;
  bool pending=false;
  float requested=NAN;
  uint32_t sent=0;
  std::string error;
  bool adjustable() const {
    return !mode.empty() && mode!="unknown" && mode!="unavailable" && mode!="off" && mode!="heat_cool" &&
      (features<0 || (features&1)) && std::isfinite(target) &&
      std::isfinite(min) && std::isfinite(max) && min<max &&
      target>=min && target<=max && std::isfinite(step) && step>0 && step<=max-min;
  }
};
struct HeatingSelection { std::array<Thermostat,MAX_THERMOSTATS> rooms{};int count=0; };
struct HeatingShared { HeatingSelection selected; };
static bool same_number(float a,float b){return a==b || (std::isnan(a)&&std::isnan(b));}
static bool change_number(float &a,float b){bool changed=!same_number(a,b);a=b;return changed;}
static std::string temperature(float f){
  if(!std::isfinite(f))return "-";
  char out[24];
  const bool two=std::fabs(f*10-std::round(f*10))>0.001f;
  snprintf(out,sizeof(out),two?"%.2f°":"%.1f°",static_cast<double>(f));
  return out;
}
static bool update_heating(HeatingSelection &s,JsonObjectConst data) {
  bool changed=false;
  for(int i=0;i<s.count;i++){
    auto &r=s.rooms[i];
    auto e=data["entities"][r.option.c_str()].as<JsonObjectConst>();
    auto a=e["attributes"].as<JsonObjectConst>();
    std::string mode=e["state"]|"",action=a["hvac_action"]|"";
    bool available=!mode.empty()&&mode!="unknown"&&mode!="unavailable";
    HeatState state=!available?HeatState::UNKNOWN:
      (action=="heating"?HeatState::HEATING:mode=="off"||action=="off"?HeatState::OFF:
       action=="idle"?HeatState::IDLE:action.empty()||action=="unknown"||action=="unavailable"?HeatState::UNKNOWN:HeatState::OTHER);
    std::string name=r.alias.empty()?(e["name"]|""):r.alias;
    if(name.empty())name=fallback_name(r.entity);
    changed|=r.name!=name||r.state!=state||r.mode!=mode;
    r.name=name;r.state=state;r.mode=mode;
    changed|=change_number(r.current,available?(a["current_temperature"]|NAN):NAN);
    changed|=change_number(r.target,available?(a["temperature"]|NAN):NAN);
    changed|=change_number(r.min,a["min_temp"]|NAN);
    changed|=change_number(r.max,a["max_temp"]|NAN);
    // HA climate entities without an explicit step use a half-degree UI step.
    changed|=change_number(r.step,a["target_temp_step"]|0.5f);
    int features=a["supported_features"]|-1;
    changed|=features!=r.features;r.features=features;
    if(r.pending && (!available || (std::isfinite(r.target)&&std::fabs(r.target-r.requested)<0.011f))){
      r.pending=false;changed=true;
      if(!available)r.error="";
    }
    if(!r.error.empty() && std::isfinite(r.target)&&std::fabs(r.target-r.requested)<0.011f){
      r.error.clear();changed=true;
    }
  }
  return changed;
}
static int heating_count(const HeatingSelection&s,HeatState state){
  int n=0;for(int i=0;i<s.count;i++)n+=s.rooms[i].state==state;return n;
}
static std::string heat_summary(SmartHomePanel*p,const HeatingSelection&s){
  if(!s.count)return tr(p,"select");
  int active=heating_count(s,HeatState::HEATING),unknown=heating_count(s,HeatState::UNKNOWN);
  return std::to_string(active)+"/"+std::to_string(s.count)+" "+tr(p,"heating_active")+(unknown?" · ?"+std::to_string(unknown):"");
}
static std::string heat_state_text(SmartHomePanel*p,const Thermostat&r){
  switch(r.state){
    case HeatState::HEATING:return tr(p,"heating_active");
    case HeatState::IDLE:return tr(p,"idle");
    case HeatState::OFF:return tr(p,"off");
    case HeatState::OTHER:return tr(p,"other_mode");
    default:return tr(p,"heat_unknown");
  }
}
static Tone heat_tone(HeatState s){
  return s==HeatState::HEATING?Tone::BUSY:s==HeatState::UNKNOWN?Tone::ALERT:Tone::NORMAL;
}
static void heat_icon(lv_obj_t*icon,bool heating,int x,int y,int w,int h){
  write(icon,ui::icon(heating?FLAME:THERMOMETER),Font::ICON,x,y,w,h,heating?Tone::BUSY:Tone::NORMAL);
}
class HeatingTile:public tessera::Tile{
 public:
  HeatingTile(SmartHomePanel*p,HeatingShared*s):plugin(p),shared(s){}
  void create(const tessera::TileContext&c)override{
    w=c.width;h=c.height;tile=c.tile;name=c.name;
    if(name.empty())name=tr(plugin,"heating");
    for(int i=1;i<=MAX_THERMOSTATS;i++){
      std::string option="climate"+std::to_string(i),key="room"+std::to_string(i);
      std::string id=c.options[option.c_str()]|"";
      if(id.compare(0,8,"climate.")!=0)continue;
      bool duplicate=false;for(int j=0;j<selection.count;j++)duplicate|=selection.rooms[j].entity==id;
      if(duplicate)continue;
      auto&r=selection.rooms[selection.count++];
      r.option=option;r.entity=id;r.alias=c.options[key.c_str()]|"";
      r.name=r.alias.empty()?fallback_name(id):r.alias;
    }
    title=label(c.parent,Font::TITLE,false);disc=ui::block(c.parent,theme::TRACK);icon=label(disc,Font::ICON);
    value=label(c.parent,Font::BODY,false);draw();
  }
  void on_state(JsonObjectConst d)override{if(update_heating(selection,d))draw();}
  void on_theme()override{draw();}
  void on_tap()override{
    shared->selected=selection;
    tessera::open_card(plugin->plugin_id(),"heating_rooms","",tile,name.c_str());
  }
 private:
  void draw(){
    bool active=heating_count(selection,HeatState::HEATING)>0;
    bool unknown=heating_count(selection,HeatState::UNKNOWN)>0;
    ui::set_card_color(CardColor::MINT);
    int p=std::max(2,ui::px(4)),g=std::max(2,ui::px(3)),b=ui::line_height(Font::BODY);
    int ih=ui::line_height(Font::ICON),iw=ui::text_width(ui::icon(THERMOMETER),Font::ICON),ds=std::max(ih,iw);
    bool show=ds<=h && w-2*p-ds-g>=ui::text_width(name,Font::BODY);
    int left=p+(show?ds+g:0),tw=std::max(1,w-left-p);
    Font tf=fit(name,Font::TITLE,tw);int th=ui::line_height(tf);
    if(th+b+g>h){tf=Font::BODY;th=b;}
    bool second=th+b+g<=h;
    int y=std::max(0,(h-th-(second?b+g:0))/2);
    visible(disc,show);
    if(show){
      position(disc,p,(h-ds)/2,ds,ds);lv_obj_set_style_radius(disc,ds/2,0);
      lv_obj_set_style_bg_color(disc,bulb_disc(active,false,ui::tone_color(Tone::BUSY,theme::INK)),0);
      heat_icon(icon,active,0,(ds-ih)/2,ds,ih);
    }
    write(title,name,tf,left,y,tw,th);visible(value,second);
    if(second)write(value,heat_summary(plugin,selection),Font::BODY,left,y+th+g,tw,b,unknown?Tone::ALERT:active?Tone::BUSY:Tone::NORMAL);
  }
  SmartHomePanel*plugin;HeatingShared*shared;HeatingSelection selection;std::string name;
  int w=0,h=0,tile=-1;lv_obj_t*title{},*disc{},*icon{},*value{};
};
// Temperature display in a room cell: two separate, centred values share the width.
struct RoomCell{
  lv_obj_t *bg{},*icon{},*name{},*actualLabel{},*targetLabel{},*actual{},*target{};
  Rect hit{};int index=-1;
  void make(lv_obj_t*p){
    bg=ui::block(p,theme::TRACK);icon=label(bg,Font::ICON);
    name=label(bg,Font::BODY,false);actualLabel=label(bg,Font::BODY);targetLabel=label(bg,Font::BODY);
    actual=label(bg,Font::TITLE);target=label(bg,Font::TITLE);
  }
};
struct TempPanel{
  lv_obj_t *bg{},*caption{},*number{};
  void make(lv_obj_t*p){bg=ui::block(p,theme::TRACK);caption=label(bg,Font::BODY);number=label(bg,Font::VALUE);}
};
// Draw plus/minus geometrically, not using any font glyph.
struct AdjustKey{
  lv_obj_t *bg{},*horizontal{},*vertical{};
  Rect hit{};
  void make(lv_obj_t*p,bool plus){
    bg=ui::block(p,theme::TRACK);horizontal=ui::block(bg,theme::INK);
    if(plus)vertical=ui::block(bg,theme::INK);
  }
  void draw(Rect r,bool enabled,CardColor card){
    hit=enabled?r:Rect{};position(bg,r.x,r.y,r.w,r.h);
    lv_obj_set_style_radius(bg,std::max(1,std::min(r.h/3,ui::px(18))),0);
    lv_obj_set_style_bg_color(bg,enabled?ui::card_color(card):ui::color(theme::TRACK),0);
    int length=std::max(1,std::min({ui::mm(9),r.h/2,r.w/3}));
    int thick=std::max(1,length/6);
    auto ink=ui::color(enabled?theme::INK:theme::MUTED);
    position(horizontal,(r.w-length)/2,(r.h-thick)/2,length,thick);
    lv_obj_set_style_radius(horizontal,thick/2,0);
    lv_obj_set_style_bg_color(horizontal,ink,0);
    if(vertical){
      position(vertical,(r.w-thick)/2,(r.h-length)/2,thick,length);
      lv_obj_set_style_radius(vertical,thick/2,0);
      lv_obj_set_style_bg_color(vertical,ink,0);
    }
  }
};
static Font temperature_font(const std::string&s,int width,int height,Font preferred=Font::VALUE){
  if(preferred==Font::VALUE && ui::text_width(s,Font::VALUE)<=width&&ui::line_height(Font::VALUE)<=height)return Font::VALUE;
  if((preferred==Font::VALUE||preferred==Font::HEADLINE)&&ui::text_width(s,Font::HEADLINE)<=width&&ui::line_height(Font::HEADLINE)<=height)return Font::HEADLINE;
  if(ui::text_width(s,Font::TITLE)<=width&&ui::line_height(Font::TITLE)<=height)return Font::TITLE;
  return Font::BODY;
}
class HeatingCard:public tessera::Card{
 public:
  HeatingCard(SmartHomePanel*p,HeatingSelection s):plugin(p),selection(std::move(s)){}
  void open(const tessera::CardContext&c)override{
    w=c.width;h=c.height;heading=label(c.parent,Font::BODY);
    for(auto &cell:cells)cell.make(c.parent);
    prev.make(c.parent);next.make(c.parent);pageLabel=label(c.parent,Font::BODY);
    detail=ui::block(c.parent,theme::PAGE);
    room=label(detail,Font::HEADLINE);status=label(detail,Font::BODY);statusIcon=label(detail,Font::ICON);
    currentPanel.make(detail);targetPanel.make(detail);message=label(detail,Font::BODY);
    minus.make(detail,false);plus.make(detail,true);
    draw();
  }
  void on_state(JsonObjectConst d)override{if(update_heating(selection,d))draw();}
  void on_theme()override{draw();}
  void on_tick(uint32_t)override{
    bool changed=false;for(int i=0;i<selection.count;i++){
      auto&r=selection.rooms[i];
      if(r.pending&&esphome::millis()-r.sent>=8000){r.pending=false;r.error=tr(plugin,"timeout");changed=true;}
    }
    if(changed)draw();
  }
  bool on_back()override{
    if(selected>=0){selected=-1;draw();return true;}
    if(page>0){page=0;draw();return true;}
    return false;
  }
  void on_tap()override{
    auto pt=tessera::tap_point();if(pt.x<0||pt.y<0)return;
    if(selected>=0){
      int delta=minus.hit.contains(pt.x,pt.y)?-1:plus.hit.contains(pt.x,pt.y)?1:0;
      if(delta)adjust(delta);return;
    }
    if(page>0&&prev.hit.contains(pt.x,pt.y)){page--;draw();return;}
    if(page+1<pages&&next.hit.contains(pt.x,pt.y)){page++;draw();return;}
    for(auto &c:cells)if(c.index>=0&&c.hit.contains(pt.x,pt.y)){selected=c.index;draw();return;}
  }
 private:
  float next_target(const Thermostat&r,int direction)const{
    if(!r.adjustable())return NAN;
    float n=std::clamp(r.target+direction*r.step,r.min,r.max);
    return std::clamp(std::round(n*100)/100,r.min,r.max);
  }
  void adjust(int direction){
    auto&r=selection.rooms[selected];
    float n=next_target(r,direction);
    if(r.pending||!std::isfinite(n)||std::fabs(n-r.target)<0.001f)return;
    JsonDocument fields;fields["temperature"]=n;
    r.requested=n;r.error.clear();
    if(tessera::action("climate.set_temperature",r.entity.c_str(),fields)){
      r.pending=true;r.sent=esphome::millis();
    }else r.error=tr(plugin,"failed");
    draw();
  }
  void nav(Nav&n,Rect r,const std::string&s,bool enabled,CardColor color=CardColor::GRAY){
    n.hit=enabled?r:Rect{};position(n.bg,r.x,r.y,r.w,r.h);
    lv_obj_set_style_radius(n.bg,std::max(1,std::min(r.h/3,ui::px(18))),0);
    lv_obj_set_style_bg_color(n.bg,enabled?ui::card_color(color):ui::color(theme::TRACK),0);
    Font f=Font::BODY;
    int b=ui::line_height(f);write(n.text,s,f,0,std::max(0,(r.h-b)/2),r.w,b,Tone::NORMAL);
    if(!enabled)ui::set_color(n.text,theme::MUTED);
  }
  void draw_cell(RoomCell&c,int index,Rect r,bool green){
    auto&t=selection.rooms[index];c.hit=r;c.index=index;visible(c.bg,true);
    position(c.bg,r.x,r.y,r.w,r.h);
    lv_obj_set_style_radius(c.bg,std::min(r.h/3,std::max(1,ui::px(18))),0);
    lv_obj_set_style_bg_color(c.bg,ui::card_color(green?CardColor::GREEN:CardColor::MINT),0);
    int p=std::max(3,std::min(ui::px(8),r.w/10)),g=std::max(2,ui::px(3)),b=ui::line_height(Font::BODY);
    int ih=ui::line_height(Font::ICON),iw=ui::text_width(ui::icon(THERMOMETER),Font::ICON),ds=std::max(ih,iw);
    bool show=ds<=r.w/3&&ds<=r.h;
    int namew=std::max(1,r.w-2*p-(show?ds+g:0));
    int row=std::max(b,show?ih:0),inner=std::max(2,r.w-2*p),half=std::max(1,(inner-g)/2);
    int valueh=std::max(b,r.h-row-b-2*g-2*std::max(2,ui::px(3)));
    std::string av=temperature(t.current),tv=temperature(t.target);
    Font af=temperature_font(av,half,valueh),tf=temperature_font(tv,half,valueh,Font::TITLE);
    if(af==Font::TITLE||af==Font::BODY)tf=Font::BODY;
    int vh=std::max(ui::line_height(af),ui::line_height(tf));
    int stack=row+b+vh+2*g,y=std::max(0,(r.h-stack)/2);
    visible(c.icon,show);
    if(show)heat_icon(c.icon,t.state==HeatState::HEATING,p,y,ds,ih);
    write(c.name,t.name,Font::BODY,p+(show?ds+g:0),y+(row-b)/2,namew,b);
    int vy=y+row+g;
    std::string target_caption=tr(plugin,"target_short");
    if(t.pending)target_caption+=" ...";else if(!t.error.empty())target_caption+=" !";else if(t.state==HeatState::UNKNOWN)target_caption+=" ?";
    write(c.actualLabel,tr(plugin,"current_short"),Font::BODY,p,vy,half,b);
    write(c.targetLabel,target_caption,Font::BODY,p+half+g,vy,inner-half-g,b,t.error.empty()?Tone::NORMAL:Tone::ALERT);
    write(c.actual,av,af,p,vy+b+g+(vh-ui::line_height(af))/2,half,ui::line_height(af),heat_tone(t.state));
    write(c.target,tv,tf,p+half+g,vy+b+g+(vh-ui::line_height(tf))/2,inner-half-g,ui::line_height(tf));
  }
  void draw_panel(TempPanel&panel,Rect r,const std::string&caption,const std::string&value,bool target,Tone tone){
    position(panel.bg,r.x,r.y,r.w,r.h);
    lv_obj_set_style_radius(panel.bg,std::max(1,std::min(r.h/4,ui::px(18))),0);
    lv_obj_set_style_bg_color(panel.bg,target?ui::card_color(CardColor::MINT):ui::color(theme::TRACK),0);
    const int p=std::max(2,ui::px(5)),g=std::max(2,ui::px(5)),b=ui::line_height(Font::BODY);
    int inner=std::max(1,r.w-2*p);
    Font f=temperature_font(value,inner,std::max(1,r.h-b-g-2*p));
    int vh=ui::line_height(f),y=std::max(0,(r.h-b-g-vh)/2);
    write(panel.caption,caption,Font::BODY,p,y,inner,b);
    write(panel.number,value,f,p,y+b+g,inner,vh,tone);
  }
  void draw_detail(){
    auto&r=selection.rooms[selected];visible(detail,true);position(detail,0,0,w,h);
    int p=std::max(2,ui::px(7)),g=std::max(3,ui::px(6)),b=ui::line_height(Font::BODY);
    Font rf=temperature_font(r.name,std::max(1,w-2*p),std::max(1,h/6),Font::HEADLINE);
    int rh=ui::line_height(rf);
    int ih=ui::line_height(Font::ICON),sh=std::max(ih,b);
    // Keep a status line and control feedback visible, using the remaining height for
    // the two readings and the large touch keys rather than centring a small stack.
    int status_y=p+rh+g/2,panels_y=status_y+sh+g;
    int footer_y=h-p-b,available=footer_y-g-panels_y;
    if(available<2*b+ui::mm(8)+g){
      p=std::max(1,ui::px(3));g=std::max(1,ui::px(3));rf=Font::TITLE;rh=ui::line_height(rf);sh=b;
      status_y=p+rh;panels_y=status_y+sh+g;footer_y=h-p-b;available=footer_y-g-panels_y;
    }
    int buttons_h=std::max(1,std::min(std::max(ui::mm(10),available*35/100),std::max(1,available-g-2*b)));
    int panels_h=std::max(1,available-g-buttons_h);
    int btn_y=panels_y+panels_h+g;
    int half=std::max(1,(w-2*p-g)/2),right=p+half+g,rightw=std::max(1,w-p-right);
    write(room,r.name,rf,p,p,std::max(1,w-2*p),rh);
    std::string st=heat_state_text(plugin,r);
    int iw=std::max(ih,ui::text_width(ui::icon(THERMOMETER),Font::ICON));
    bool show=sh>=ih&&iw+g+ui::text_width(st,Font::BODY)<=w-2*p;
    int sw=std::min(w-2*p-(show?iw+g:0),ui::text_width(st,Font::BODY)+g);
    int sx=std::max(p,(w-sw-(show?iw+g:0))/2);
    visible(statusIcon,show);
    if(show)heat_icon(statusIcon,r.state==HeatState::HEATING,sx,status_y+(sh-ih)/2,iw,ih);
    write(status,st,Font::BODY,sx+(show?iw+g:0),status_y+(sh-b)/2,std::max(1,sw),b,heat_tone(r.state));
    draw_panel(currentPanel,{p,panels_y,half,panels_h},tr(plugin,"current_short"),temperature(r.current),false,Tone::NORMAL);
    draw_panel(targetPanel,{right,panels_y,rightw,panels_h},tr(plugin,"target_short"),temperature(r.target),true,Tone::NORMAL);
    bool enable=r.adjustable()&&!r.pending;
    minus.draw({p,btn_y,half,buttons_h},enable&&next_target(r,-1)<r.target-0.001f,CardColor::GREEN);
    plus.draw({right,btn_y,rightw,buttons_h},enable&&next_target(r,1)>r.target+0.001f,CardColor::MINT);
    std::string msg=r.pending?tr(plugin,"waiting")+": "+temperature(r.requested):!r.error.empty()?r.error:!r.adjustable()?tr(plugin,"no_adjust"):"";
    write(message,msg,Font::BODY,p,footer_y,std::max(1,w-2*p),b,!r.error.empty()?Tone::ALERT:r.pending?Tone::ACCENT:Tone::NORMAL);
  }
  void draw(){
    bool in_detail=selected>=0;
    visible(heading,!in_detail);visible(detail,in_detail);
    if(in_detail){
      for(auto&c:cells)visible(c.bg,false);
      visible(prev.bg,false);visible(next.bg,false);visible(pageLabel,false);draw_detail();return;
    }
    int g=std::max(2,ui::px(4)),b=ui::line_height(Font::BODY),th=ui::line_height(Font::TITLE),ih=ui::line_height(Font::ICON);
    int min_h=std::max(ui::mm(12),std::max(b,ih)+th+b+2*ui::px(2)+2*ui::px(4));
    int navh=std::max(ui::mm(8),b+g),area=std::max(1,h-b-g);
    int cols=w>=ui::mm(43)?2:1;
    auto rows_for=[&](int a){return std::max(1,std::min(MAX_THERMOSTATS/cols,(a+g)/(min_h+g)));};
    int rows=rows_for(area),capacity=cols*rows;bool paginated=selection.count>capacity;
    if(paginated){area=std::max(1,area-navh-g);rows=rows_for(area);capacity=cols*rows;}
    pages=std::max(1,(selection.count+capacity-1)/capacity);page=std::min(page,pages-1);
    write(heading,heat_summary(plugin,selection),Font::BODY,0,0,w,b,heating_count(selection,HeatState::UNKNOWN)?Tone::ALERT:Tone::NORMAL);
    int start=page*capacity,n=std::max(0,std::min(capacity,selection.count-start));
    int used_rows=std::max(1,(std::min(capacity,selection.count)+cols-1)/cols);
    int cellh=std::max(1,std::min(min_h+ui::px(8),(area-(used_rows-1)*g)/used_rows));
    for(int i=0;i<MAX_THERMOSTATS;i++){
      auto&c=cells[i];if(i>=n){c.index=-1;c.hit={};visible(c.bg,false);continue;}
      int row=i/cols,col=i%cols,cw=(w-(cols-1)*g)/cols,left=col*(cw+g);
      draw_cell(c,start+i,{left,b+g+row*(cellh+g),col==cols-1?w-left:cw,cellh},((start/cols+row+col)%2)==0);
    }
    visible(prev.bg,paginated);visible(next.bg,paginated);visible(pageLabel,paginated);
    if(paginated){
      int nw=(w-2*g)/3,y=h-navh;
      nav(prev,{0,y,nw,navh},tr(plugin,"prev"),page>0);
      nav(next,{w-nw,y,nw,navh},tr(plugin,"next"),page+1<pages);
      write(pageLabel,std::to_string(page+1)+" / "+std::to_string(pages),Font::BODY,nw+g,y+(navh-b)/2,w-2*nw-2*g,b);
    }else{prev.hit={};next.hit={};}
  }
  SmartHomePanel*plugin;HeatingSelection selection;std::array<RoomCell,MAX_THERMOSTATS>cells;
  Nav prev,next;AdjustKey minus,plus;TempPanel currentPanel,targetPanel;
  lv_obj_t *heading{},*pageLabel{},*detail{},*room{},*status{},*statusIcon{},*message{};
  int w=0,h=0,page=0,pages=1,selected=-1;
};

void SmartHomePanel::setup(){
  // One shared selection per plugin instance, used only while opening a card.
  auto shared=std::make_shared<Shared>();
  add_tile("lighting",[this,shared](){return new LightingTile(this,shared.get());});
  add_card("lights",[this,shared](){return new LightsCard(this,shared->selected);},true);
  auto heating=std::make_shared<HeatingShared>();
  add_tile("heating",[this,heating](){return new HeatingTile(this,heating.get());});
  add_card("heating_rooms",[this,heating](){return new HeatingCard(this,heating->selected);},true);
}
}
