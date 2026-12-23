#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
// Matching a VID/PID is deliberately separate from parsing device-supplied text.
// A driver entry is one printable model family. Models that share the same
// ZjStream encoder are still listed separately when they need their own runtime
// firmware file (HP 1018 vs 1020) or no firmware at all (HP 1022).
typedef enum { DRIVER_NONE, DRIVER_HP1018, DRIVER_HP1020, DRIVER_HP1022 } driver_id_t;
typedef struct {
 driver_id_t id;
 const char *key;      // API id used by the web page
 const char *brand;    // shown in the model picker
 const char *model;
 const char *usb;      // primary USB ID shown in diagnostics
 bool needs_fw;        // printer must receive a runtime firmware after power-on
 const char *url;      // official plugin fetched by the device (empty if no firmware needed)
 const char *fw_name;  // gzip entry inside the official plugin
 uint32_t fw_bytes;    // exact uncompressed firmware length
 uint8_t fw_sha[32];   // SHA-256 of the uncompressed firmware
} driver_entry_t;
static const driver_entry_t driver_table[]={
 {DRIVER_HP1018,"hp1018","惠普 HP","LaserJet 1018","03f0:4117",true,
  "https://www.openprinting.org/download/printdriver/auxfiles/HP/plugins/hp_laserjet_1018.plugin",
  "hp_laserjet_1018.fw.gz",129287,
  {0xb7,0x51,0x7a,0x2b,0x66,0x70,0xe9,0x64,0xde,0x9d,0xf2,0x3f,0xec,0x60,0x0e,0x05,0xe3,0xc5,0x4e,0x09,0xbb,0x62,0x18,0x3b,0x45,0x3a,0x1f,0xfa,0xae,0x57,0x11,0xbf}},
 {DRIVER_HP1020,"hp1020","惠普 HP","LaserJet 1020 / 1020 Plus","03f0:2b17",true,
  "https://www.openprinting.org/download/printdriver/auxfiles/HP/plugins/hp_laserjet_1020.plugin",
  "hp_laserjet_1020.fw.gz",128999,
  {0x9a,0x6d,0x03,0xc8,0x58,0xd9,0xcf,0x64,0xba,0x86,0xfd,0xbe,0x6c,0xf0,0xbe,0xec,0x12,0x97,0xd2,0xe4,0x5e,0x60,0x61,0x62,0xb1,0x9f,0x38,0x57,0xef,0xae,0x4f,0xf4}},
 {DRIVER_HP1022,"hp1022","惠普 HP","LaserJet 1022 / 1022n / 1022nw","03f0:2c17",false,"","",0,{0}},
};
#define DRIVER_COUNT (sizeof driver_table/sizeof driver_table[0])
static const struct { uint16_t vid,pid; driver_id_t id; } driver_usb[]={
 {0x03f0,0x4117,DRIVER_HP1018}, // HP LaserJet 1018
 {0x03f0,0x2b17,DRIVER_HP1020}, // HP LaserJet 1020 / 1020 Plus
 {0x03f0,0x2c17,DRIVER_HP1022}, // HP LaserJet 1022
 {0x03f0,0x2d17,DRIVER_HP1022}, // HP LaserJet 1022n
 {0x03f0,0x3017,DRIVER_HP1022}, // HP LaserJet 1022nw
};
static inline driver_id_t driver_for(uint16_t vid,uint16_t pid){
 for(unsigned i=0;i<sizeof driver_usb/sizeof driver_usb[0];i++)
  if(driver_usb[i].vid==vid&&driver_usb[i].pid==pid)return driver_usb[i].id;
 return DRIVER_NONE;
}
static inline const driver_entry_t *driver_lookup(driver_id_t id){
 for(unsigned i=0;i<DRIVER_COUNT;i++)
  if(driver_table[i].id==id)return &driver_table[i];
 return NULL;
}
static inline const driver_entry_t *driver_from_key(const char *key){
 if(!key||!*key)return NULL;
 for(unsigned i=0;i<DRIVER_COUNT;i++)
  if(!strcmp(driver_table[i].key,key))return &driver_table[i];
 return NULL;
}
