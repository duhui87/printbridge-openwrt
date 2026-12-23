// GPL-2.0-or-later. Based on encode.js, hp1020-macos-driver and JBIG-KIT.
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include "jbig_ar.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define LARGE(n) heap_caps_malloc(n,MALLOC_CAP_SPIRAM)
#else
#define LARGE(n) malloc(n)
#endif
#define CAP (5600*1024)
typedef uint8_t U;
extern void encode_zero_run(struct jbg_arenc_state*,unsigned);
typedef struct {
 struct jbg_arenc_state s;
 U *buf, lines[2][624],cache[4][624],in[2481*3+6],head[1796];
 int pos,start,y,width,height,stride;
 bool old;
} Page;
static void output(int b,void *arg){
 Page *p=arg;
 if(p->pos<CAP)p->buf[p->pos++]=b;
}
static void line(Page *p){
 int y=p->y++;
 U *a=p->lines[y&1],*b=p->lines[!(y&1)];
 if(!(y%128)){p->start=p->pos;arith_encode_init(&p->s,y!=0);}
 bool same=!memcmp(a,b,p->stride);
 arith_encode(&p->s,405,same==p->old);p->old=same;
 if(!same){
  unsigned zeros=0;
  uint32_t l=0,u=b[0]<<8;
  for(int k=0;k<p->stride;k++){
   l|=a[k];if(k+1<p->stride)u|=b[k+1];
   // Only these bits can affect current pixels or contexts in the next 8 shifts.
   if(!(l&0xfff)&&!(u&0x7ffc0)){
    zeros+=8;l<<=8;u<<=8;continue;
   }
   if(zeros){encode_zero_run(&p->s,zeros);zeros=0;}
   for(int i=0;i<8;i++){
    l<<=1;u<<=1;arith_encode(&p->s,((u>>10)&1008)|((l>>9)&15),(l>>8)&1);
   }
  }
  if(zeros)encode_zero_run(&p->s,zeros);
 }
 if(p->y%128==0||p->y==p->height){
  arith_encode_flush(&p->s);
  if(p->pos>=CAP)return;
  while(p->pos>p->start&&!p->buf[p->pos-1])p->pos--;
  if(p->pos>p->start&&p->buf[p->pos-1]==255)output(0,p);
  output(255,p);output(2,p);
 }
#ifdef ESP_PLATFORM
 if(!(y%32))vTaskDelay(1);
#endif
}
static uint32_t get(const U *b){return (uint32_t)b[0]<<24|b[1]<<16|b[2]<<8|b[3];}
static U *word(U *b,uint32_t v){*b++=v>>24;*b++=v>>16;*b++=v>>8;*b++=v;return b;}
static U *record(U *b,int t,int size,int n,const int *a){
 b=word(word(word(word(b,16+12*n+size),t),n),(n*12<<16)|0x5a5a);
 while(n--){b=word(word(word(b,12),(a[0]<<16)|256),a[1]);a+=2;}
 return b;
}
#define UEL "\033%-12345X"
static int finish(Page *p){
 static const char intro[]=UEL "@PJL JOB\n@PJL SET JAMRECOVERY=OFF\n@PJL SET DENSITY=3\n@PJL SET ECONOMODE=OFF\n@PJL SET RET=MEDIUM\n@PJL INFO STATUS\n@PJL USTATUS DEVICE = ON\n@PJL USTATUS JOB = ON\n@PJL USTATUS PAGE = ON\n@PJL USTATUS TIMED = 30\n@PJL SET JOBATTR=\"JobAttr4=20000101000000\"\0" UEL "JZJZ";
 static const char end[]=UEL "@PJL EOJ\n" UEL;
 U *h=p->head,*b=p->buf;
 memcpy(h,intro,sizeof intro-1);h+=sizeof intro-1;
 int w=p->width,r=p->height;
 h=record(h,0,0,3,(int[]){1,0,2,1,0,0});
 h=record(h,2,0,13,(int[]){23,0,17,w,18,r,16,1,12,w,13,r,7,1,8,600,9,600,5,7,4,1,3,9,6,1});
 h=record(h,4,20,0,NULL);
 h=word(word(word(word(word(h,256),p->stride*8),r),128),0x035c);
 int off=h-p->head,n=p->pos,m=(n+65535)/65536,pad=16+((-n)&3);
 int last=off+n+16*m;
 if(last+pad+48+sizeof end>CAP)return 0;
 for(int i=m-1;i>=0;i--){
  int start=i*65536,len=i==m-1?n-start:65536;
  U *q=b+off+start+16*i;
  memmove(q+16,b+start,len);record(q,5,len+(i==m-1?pad:0),0,NULL);
 }
 memcpy(b,p->head,off);memset(b+last,0,pad);
 h=b+last+pad;
 h=record(record(record(h,6,0,0,NULL),3,0,0,NULL),1,0,0,NULL);
 memcpy(h,end,sizeof end-1);return h-b+sizeof end-1;
}
typedef int (*Reader)(void*,U*,int);
static bool page(Page *p,void *ctx,Reader read,bool apple){
 U *h=p->head;
 unsigned w=get(h+(apple?12:372)),r=get(h+(apple?16:376)),dpi=get(h+(apple?20:276));
 unsigned bits=apple?h[0]:get(h+388),cs=apple?h[1]:get(h+400);
 bool ink=!apple&&cs==3;
 if(dpi!=300||w<2479||w>2482||r<3506||r>3509)return false;
 if(!apple&&(get(h+280)!=dpi||get(h+396)||get(h+392)!=(w*bits+7)/8||get(h+384)!=(bits==1?1:8)))return false;
 if(bits==24){if(cs!=1&&(apple||cs!=19))return false;}
 else if((bits!=8&&bits!=1)||(cs!=0&&!ink&&(apple||cs!=18)))return false;
 int unit=(bits+7)/8,bytes=(w*bits+7)/8;
 p->width=4960;p->height=7016;p->stride=624;
 static const U d[]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
 for(int y=0;y<(int)r;){
  U rep;
  if(read(ctx,&rep,1)!=1||y+rep>=(int)r)return false;
  for(int j=0;j<bytes;){
   U c;if(read(ctx,&c,1)!=1)return false;
   if(c==128){memset(p->in+j,ink?0:255,bytes-j);break;}
   int n=(c>128?257-c:c+1)*unit;
   if(j+n>bytes||read(ctx,p->in+j,c>128?n:unit)!=1)return false;
   if(c<128&&unit==1)memset(p->in+j,p->in[j],n);
   else if(c<128)for(int k=unit;k<n;k+=unit)memcpy(p->in+j+k,p->in+j,unit);
   j+=n;
  }
  // The 4x4 ordered dither repeats after four output rows.
  unsigned cached=0;
  y+=rep+1;
  while(p->y<y*2&&p->y<p->height){
   int phase=p->y&3;
   U *out=p->lines[p->y&1],*row=p->cache[phase];
   if(!(cached&(1u<<phase))){
    memset(row,0,624);
    int t0=8+16*d[phase*4],t1=8+16*d[phase*4+1];
    int t2=8+16*d[phase*4+2],t3=8+16*d[phase*4+3];
    if(bits==8){
     if(w<2480)p->in[w]=ink?0:255;
     for(int i=0;i<620;i++){
      U *v=p->in+4*i;
      int a=v[0],b=v[1],c=v[2],e=v[3];
      if(ink){a=255-a;b=255-b;c=255-c;e=255-e;}
      row[i]=((a<t0)<<7)|((a<t1)<<6)|((b<t2)<<5)|((b<t3)<<4)|
             ((c<t0)<<3)|((c<t1)<<2)|((e<t2)<<1)|(e<t3);
     }
    }else{
     for(unsigned x=0;x<w&&x<2480;x++){
      U *v=p->in+(bits==1?x/8:x*unit);
      int g=bits==1?((*v&(128>>(x%8)))?255:0):(77*v[0]+150*v[1]+29*v[2])>>8;
      if(ink)g=255-g;
      int pair=x&1?2*(g<t2)+(g<t3):2*(g<t0)+(g<t1);
      row[x/4]|=pair<<(6-2*(x&3));
     }
    }
    cached|=1u<<phase;
   }
   memcpy(out,row,624);
   line(p);
  }
 }
 while(p->y<p->height){memset(p->lines[p->y&1],0,624);line(p);}
 return true;
}
// emit takes ownership, including on USB failure
int raster(void *ctx,Reader read,bool (*emit)(U*,size_t)){
 U sig[12];if(read(ctx,sig,4)!=1)return -1;
 bool apple=!memcmp(sig,"UNIR",4);unsigned count=0;
 if(apple){
  if(read(ctx,sig+4,8)!=1||memcmp(sig,"UNIRAST\0",8))return -1;
  count=get(sig+8);
 }else if(memcmp(sig,"RaS2",4))return -1;
 for(int i=0;;i++){
  Page *p=calloc(1,sizeof(Page));if(!p)return -2;
  int rc=read(ctx,p->head,apple?32:1796);
  if(rc!=1||i>=100||(count&&(unsigned)i>=count)){free(p);return !rc&&i&&(!count||count==(unsigned)i)?i:-1;}
  p->s.file=p;p->s.byte_out=output;
  U *b=p->buf=LARGE(CAP);if(!b){free(p);return -2;}
  int n=page(p,ctx,read,apple)?finish(p):0;free(p);
  if(!n){free(b);return -1;}
  if(!emit(b,n))return -2;
 }
}
