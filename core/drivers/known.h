#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
// Known printer models for read-only identification (recognition does not imply a driver).
typedef enum { MODEL_SUPPORTED, MODEL_PLANNED, MODEL_LATER } model_status_t;
typedef struct {
 const char *brand;
 const char *model;
 const char *proto;   // protocol family / planned driver
 model_status_t status;
 const char *match;   // '|' separated case-insensitive MDL keywords (fallback when VID/PID is unknown)
} known_model_t;
static const known_model_t
 km_hp1020={"惠普 HP","LaserJet 1020 / 1020 Plus","ZjStream",MODEL_SUPPORTED,"1020"},
 km_hp1018={"惠普 HP","LaserJet 1018","ZjStream",MODEL_SUPPORTED,"1018"},
 km_hp1022={"惠普 HP","LaserJet 1022 / 1022n / 1022nw","ZjStream",MODEL_SUPPORTED,"1022"},
 km_hp1010={"惠普 HP","LaserJet 1010","ZjStream（待核实）",MODEL_LATER,"1010"},
 km_hp1005={"惠普 HP","LaserJet 1005","ZjStream",MODEL_LATER,"LaserJet 1005|LJ 1005"},
 km_hpp1005={"惠普 HP","LaserJet P1005","XQX",MODEL_PLANNED,"P1005"},
 km_hpp1006={"惠普 HP","LaserJet P1006","XQX",MODEL_PLANNED,"P1006"},
 km_hpp1007={"惠普 HP","LaserJet P1007","XQX",MODEL_PLANNED,"P1007"},
 km_hpp1008={"惠普 HP","LaserJet P1008","XQX",MODEL_PLANNED,"P1008"},
 km_hpm1005={"惠普 HP","LaserJet M1005 MFP","XQX",MODEL_PLANNED,"M1005"},
 km_hpp1108={"惠普 HP","LaserJet Pro P1108","P1102 系列（待确认）",MODEL_LATER,"1108"},
 km_hp1320={"惠普 HP","LaserJet 1320","PCL / PostScript",MODEL_PLANNED,"1320"},
 km_hpcp1025={"惠普 HP","Color LaserJet CP1025 / CP1025nw","ZjStream（彩色）",MODEL_LATER,"1025"},
 km_lbp2900={"佳能 Canon","LBP2900 / LBP2900B","CAPT",MODEL_PLANNED,"LBP2900|LBP 2900"},
 km_mg2400={"佳能 Canon","PIXMA MG2400 系列","喷墨（待评估）",MODEL_LATER,"MG24"},
 km_hl2200={"兄弟 Brother","HL-2200 系列（含 HL-2240D）","HBP（brlaser）",MODEL_PLANNED,"HL-22|2240"},
 km_m2070={"三星 Samsung","Xpress M2070 系列","QPDL/SPL2（SpliX）",MODEL_PLANNED,"M2070"},
 km_r330={"爱普生 Epson","Stylus Photo R330","喷墨（待评估）",MODEL_LATER,"R330"};
static const known_model_t *const known_models[]={
 &km_hp1020,&km_hp1018,&km_hp1022,&km_hp1010,&km_hp1005,&km_hpp1005,&km_hpp1006,&km_hpp1007,&km_hpp1008,
 &km_hpm1005,&km_hpp1108,&km_hp1320,&km_hpcp1025,&km_lbp2900,&km_mg2400,&km_hl2200,&km_m2070,&km_r330,
};
static const struct { uint16_t vid,pid; const known_model_t *m; } known_usb[]={
 {0x03f0,0x2b17,&km_hp1020},  // HP LaserJet 1020
 {0x03f0,0x4117,&km_hp1018},  // HP LaserJet 1018
 {0x03f0,0x2c17,&km_hp1022},  // HP LaserJet 1022
 {0x03f0,0x2d17,&km_hp1022},  // HP LaserJet 1022n
 {0x03f0,0x3017,&km_hp1022},  // HP LaserJet 1022nw
 {0x03f0,0x0c17,&km_hp1010},  // HP LaserJet 1010
 {0x03f0,0x1317,&km_hp1005},  // HP LaserJet 1005
 {0x03f0,0x3d17,&km_hpp1005}, // HP LaserJet P1005 (before runtime firmware)
 {0x03f0,0x3e17,&km_hpp1006}, // HP LaserJet P1006 (before runtime firmware)
 {0x03f0,0x4817,&km_hpp1007}, // HP LaserJet P1007
 {0x03f0,0x4917,&km_hpp1008}, // HP LaserJet P1008
 {0x03f0,0x002a,&km_hpp1108}, // HP LaserJet Pro P1108
 {0x03f0,0x1d17,&km_hp1320},  // HP LaserJet 1320
 {0x03f0,0x112a,&km_hpcp1025},// HP Color LaserJet CP1025
 {0x03f0,0x0b2a,&km_hpcp1025},// HP Color LaserJet CP1025nw
 {0x04a9,0x2676,&km_lbp2900}, // Canon LBP2900 / LBP2900B
 {0x04a9,0x176c,&km_mg2400},  // Canon PIXMA MG2400 series
 {0x04f9,0x0040,&km_hl2200},  // Brother HL-2240D series
 {0x04e8,0x3469,&km_m2070},   // Samsung Xpress M2070 series
};
static inline int known_ci_has(const char *hay,const char *needle){
 if(!hay||!needle||!*needle)return 0;
 size_t n=strlen(needle);
 for(;*hay;hay++){
  size_t i=0;
  while(i<n&&hay[i]&&tolower((unsigned char)hay[i])==tolower((unsigned char)needle[i]))i++;
  if(i==n)return 1;
 }
 return 0;
}
static const known_model_t *known_by_usb(uint16_t vid,uint16_t pid){
 if(!vid&&!pid)return NULL;
 for(unsigned i=0;i<sizeof known_usb/sizeof known_usb[0];i++)
  if(known_usb[i].vid==vid&&known_usb[i].pid==pid)return known_usb[i].m;
 return NULL;
}
static const known_model_t *known_by_text(const char *make,const char *model){
 char text[160];
 size_t n=0;
 if(make&&*make){n+=snprintf(text+n,sizeof text-n,"%s ",make);if(n>=sizeof text)return NULL;}
 if(model&&*model)snprintf(text+n,sizeof text-n,"%s",model);
 else if(!n)return NULL;
 for(unsigned i=0;i<sizeof known_models/sizeof known_models[0];i++){
  const char *brand=strrchr(known_models[i]->brand,' ');
  brand=brand?brand+1:known_models[i]->brand;
  if(!known_ci_has(text,brand)&&!(strcmp(brand,"HP")==0&&known_ci_has(text,"Hewlett")))continue;
  const char *p=known_models[i]->match;
  while(p&&*p){
   const char *bar=strchr(p,'|');
   size_t len=bar?(size_t)(bar-p):strlen(p);
   if(len&&len<40){
    char key[40];
    memcpy(key,p,len);key[len]=0;
    if(known_ci_has(text,key))return known_models[i];
   }
   p=bar?bar+1:NULL;
  }
 }
 return NULL;
}
static inline const known_model_t *known_match(uint16_t vid,uint16_t pid,const char *make,const char *model){
 const known_model_t *m=known_by_usb(vid,pid);
 if(m)return m;
 return known_by_text(make,model);
}
static inline const char *known_status_text(model_status_t s){
 switch(s){
  case MODEL_SUPPORTED:return "已支持";
  case MODEL_PLANNED:return "计划中";
  default:return "后续支持";
 }
}
static inline const char *known_proto_from_cmd(const char *cmd){
 if(!cmd||!*cmd)return "";
 if(known_ci_has(cmd,"PCL"))return "PCL（设备声明）";
 if(known_ci_has(cmd,"POSTSCRIPT"))return "PostScript（设备声明）";
 if(known_ci_has(cmd,"ZJS"))return "ZjStream（设备声明）";
 if(known_ci_has(cmd,"CAPT"))return "CAPT（设备声明）";
 if(known_ci_has(cmd,"XQX"))return "XQX（设备声明）";
 if(known_ci_has(cmd,"ESC/P"))return "ESC/P（设备声明）";
 if(known_ci_has(cmd,"PDF"))return "PDF（设备声明）";
 return "";
}
