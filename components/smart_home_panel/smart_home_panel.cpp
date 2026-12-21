#include "smart_home_panel.h"
#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <memory>

namespace esphome::smart_home_panel {
namespace ui = tessera::ui;
using tessera::Font;
using tessera::Tone;
using tessera::CardColor;
constexpr int MAX_LIGHTS = 12;
constexpr int MAX_VISIBLE = 6;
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
    title=label(c.parent,Font::TITLE);icon=label(c.parent,Font::ICON);
    value=label(c.parent,Font::TITLE);hint=label(c.parent,Font::BODY);
    draw();
  }
  void on_state(JsonObjectConst d) override { if(update(selection,d)) draw(); }
  void on_theme() override { draw(); }
  void on_tap() override {
    shared->selected=selection;
    tessera::open_card(plugin->plugin_id(),"lights","",tile,name.c_str());
  }
 private:
  void draw(){
    const int on=count_state(selection,State::ON), unknown=count_state(selection,State::UNKNOWN);
    ui::set_card_color(on?CardColor::YELLOW:CardColor::GRAY);
    const int p=ui::px(4),g=ui::px(3),b=ui::line_height(Font::BODY);
    const int ih=ui::line_height(Font::ICON),width=std::max(1,w-2*p);
    const std::string text=summary(plugin,selection);
    Font tf=fit(name,Font::TITLE,width),vf=fit(text,Font::TITLE,width);
    int th=ui::line_height(tf),vh=ui::line_height(vf);
    bool show_icon=ih+th+vh+2*g<=h-2*p;
    bool show_hint=unknown>0 && th+vh+(show_icon?ih+g:0)+b+2*g<=h-2*p;
    int total=th+g+vh+(show_icon?ih+g:0)+(show_hint?b+g:0);
    int y=std::max(0,(h-total)/2);
    visible(icon,show_icon);
    if(show_icon){write(icon,ui::icon(BULB),Font::ICON,p,y,width,ih,on?Tone::BUSY:Tone::NORMAL);y+=ih+g;}
    write(title,name,tf,p,y,width,th);y+=th+g;
    visible(value,y+vh<=h);
    if(y+vh<=h)write(value,text,vf,p,y,width,vh,on?Tone::BUSY:Tone::NORMAL);
    y+=vh+g;visible(hint,show_hint);
    if(show_hint)write(hint,std::to_string(unknown)+" "+tr(plugin,"missing"),Font::BODY,p,y,width,b,Tone::ALERT);
  }
  SmartHomePanel*plugin;Shared *shared;Selection selection;std::string name;
  int w=0,h=0,tile=-1;lv_obj_t *title{},*icon{},*value{},*hint{};
};

struct Rect {
  int x=0,y=0,w=0,h=0;
  bool contains(int px,int py)const{return px>=x && px<x+w && py>=y && py<y+h;}
};
struct Cell {
  lv_obj_t *bg{},*icon{},*name{},*status{};
  Rect hit;
  int index=-1;
  void make(lv_obj_t *p) {
    bg=ui::block(p,theme::TRACK); icon=label(bg,Font::ICON);
    name=label(bg,Font::TITLE);status=label(bg,Font::BODY);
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
    w=c.width;h=c.height;heading=label(c.parent,Font::TITLE);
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
  void draw_cell(Cell&c,int index,Rect r){
    c.index=index;c.hit=r;visible(c.bg,true);
    const auto&l=selection.lights[index];
    const bool lit=l.state==State::ON,known=l.state!=State::UNKNOWN;
    position(c.bg,r.x,r.y,r.w,r.h);
    int pad=ui::px(4),gap=ui::px(2),b=ui::line_height(Font::BODY),ih=ui::line_height(Font::ICON);
    int inner=std::max(1,r.w-2*pad);
    Font f=fit(l.name,Font::TITLE,inner);
    int nh=ui::line_height(f);
    std::string state=!l.error.empty()?l.error:l.pending?tr(plugin,"waiting"):tr(plugin,lit?"on":known?"off":"unknown");
    bool icon_fits=ih+nh+b+2*gap+2*pad<=r.h;
    int total=nh+b+gap+(icon_fits?ih+gap:0),y=std::max(0,(r.h-total)/2);
    lv_obj_set_style_bg_color(c.bg,lit?lv_color_mix(ui::card_color(CardColor::YELLOW),ui::color(theme::TRACK),120):ui::color(theme::TRACK),0);
    lv_obj_set_style_border_width(c.bg,lit?2:1,0);
    lv_obj_set_style_border_color(c.bg,lit?ui::tone_color(Tone::BUSY,theme::INK):ui::color(theme::TRACK),0);
    visible(c.icon,icon_fits);
    if(icon_fits){write(c.icon,ui::icon(BULB),Font::ICON,pad,y,inner,ih,lit?Tone::BUSY:Tone::NORMAL);if(!lit)ui::set_color(c.icon,theme::MUTED);y+=ih+gap;}
    write(c.name,l.name,f,pad,y,inner,nh);
    y+=nh+gap;
    write(c.status,state,Font::BODY,pad,y,inner,b,!l.error.empty()||!known?Tone::ALERT:lit||l.pending?Tone::BUSY:Tone::NORMAL);
    if(known&&!lit&&!l.pending&&l.error.empty())ui::set_color(c.status,theme::MUTED);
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
    const int g=std::max(2,ui::px(5)),hh=ui::line_height(Font::TITLE),b=ui::line_height(Font::BODY);
    int navh=std::max(ui::mm(8),b+g);
    const int available=std::max(1,h-hh-g);
    const int min_height=std::max(ui::mm(14),2*b+3*g);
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
    Font hf=fit(text,Font::TITLE,w);
    write(heading,text,hf,0,0,w,hh);
    const int start=page*capacity,n=std::min(capacity,selection.count-start);
    int actual_rows=std::max(1,(n+cols-1)/cols);
    int area=std::max(1,available-(paginated?navh+g:0));
    int cellh=std::max(1,(area-(actual_rows-1)*g)/actual_rows);
    // Keep a single or final unpaired light full-width.
    for(int i=0;i<MAX_VISIBLE;i++){
      auto&c=cells[i];
      if(i>=n){c.index=-1;c.hit={};visible(c.bg,false);continue;}
      int row=i/cols,col=i%cols;
      int cw=(w-(cols-1)*g)/cols;
      int left=col*(cw+g),width=col==cols-1?w-left:cw;
      if(cols==2&&i==n-1&&col==0)width=w;
      draw_cell(c,start+i,{left,hh+g+row*(cellh+g),width,cellh});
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
void SmartHomePanel::setup(){
  // One shared selection per plugin instance, used only while opening a card.
  auto shared=std::make_shared<Shared>();
  add_tile("lighting",[this,shared](){return new LightingTile(this,shared.get());});
  add_card("lights",[this,shared](){return new LightsCard(this,shared->selected);},true);
}
}
