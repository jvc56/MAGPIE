// Exploiter of a fixed strategy file. Own policy = u8 probability per turn for 4 decision kinds:
// 0 double, cube in the middle; 1 double, own cube; 2 accept, cube was in the middle; 3 accept, doubler held the cube
#include <math.h>
#include <stddef.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
enum { NPH = 10, NPUB = 15, NPRI = 24, NB = 2*NPH*NPUB*NPRI, NS = 3*NB, NT = 7, LV = 7, NF = 16, MAXT = 200, NODES = 127 };
static const float EPUB[NPUB+1] = {0,.1,.2,.3,.4,.5,.55,.6,.65,.7,.75,.8,.85,.9,.95,1.01};
static const float EPRI[NPRI+1] = {0,.05,.1,.2,.3,.4,.45,.5,.54,.58,.62,.65,.68,.7,.72,.74,.76,.78,.8,.82,.85,.9,.95,.98,1.01};
typedef struct __attribute__((packed)) { uint16_t p,x,y; uint8_t bag,m,fx,fy,qx,qy; } Turn;
typedef struct { int32_t n,s; } GameR;
typedef struct { int32_t mode,feed,mod,pad; float d[NS],a[NS]; } Strat;
static Turn *T; static GameR *G; static int64_t *S; static int ng; static uint8_t bpub[65536],bpri[65536],bph[256];
static uint8_t *Q4; // policy, 4 per turn
static Strat O;     // the opponent
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+1e-9*t.tv_nsec;}
static void *rd(const char*fn,size_t*n){FILE*f=fopen(fn,"rb");if(!f){perror(fn);exit(1);}fseek(f,0,2);*n=ftell(f);rewind(f);void*p=malloc(*n);if(fread(p,1,*n,f)!=*n)exit(1);fclose(f);return p;}
static void load(const char*pre){char fn[400];size_t n;snprintf(fn,400,"%s.turns",pre);T=rd(fn,&n);snprintf(fn,400,"%s.games",pre);G=rd(fn,&n);ng=n/8;
  S=malloc(8*(ng+1));S[0]=0;for(int i=0;i<ng;i++)S[i+1]=S[i]+G[i].n;
  for(int i=0;i<65536;i++){float v=i/65535.f;int b=0;while(v>=EPUB[b+1])b++;bpub[i]=b;b=0;while(v>=EPRI[b+1])b++;bpri[i]=b;}
  for(int b=0;b<256;b++)bph[b]=b==0?0:b<=7?1:b<=14?2:b<=24?3:b<=34?4:b<=44?5:b<=54?6:b<=64?7:b<=74?8:9;
  Q4=malloc(4*S[ng]);}
static void rload(Strat*s,const char*fn){FILE*f=fopen(fn,"rb");if(!f||fread(s,sizeof*s,1,f)!=1){perror(fn);exit(1);}fclose(f);if(s->mode==2||s->mod){puts("mode/mod");exit(1);}}
static uint8_t*OQ;static inline float ost(const Strat*s,const Turn*t,int k){(void)s;return OQ[4*(t-T)+k]/255.f;}
static void endfix(int64_t i){const Turn*t=T+i;if(t->bag)return;Q4[4*i]=Q4[4*i+1]=t->x>64000?255:0;Q4[4*i+2]=Q4[4*i+3]=t->y>64000?0:255;}
static void setpol(const Strat*s){(void)s;memcpy(Q4,OQ,4*S[ng]);}
static void lq(uint8_t**q,const char*fn){size_t n;*q=rd(fn,&n);if((int64_t)n!=4*S[ng]){printf("size %s\n",fn);exit(1);}}
static void par(void*(*f)(void*),void*j,size_t sz){pthread_t th[NT];for(int i=1;i<NT;i++)pthread_create(th+i,0,f,(char*)j+i*sz);f(j);for(int i=1;i<NT;i++)pthread_join(th[i],0);}
// ---- samples: gain (in cube units, my view) of doing it over not doing it, and the reach weight
static float *SY,*SW;static double EPS=.02;static int KIND,VAL=0; // VAL: games g%10==9 left out of training
typedef struct{int lo,hi;}Rg;
static void *swork(void*a){Rg*r=a;const int k0=KIND;
  for(int g=r->lo;g<r->hi;g++){const int n=G[g].n;const int64_t s=S[g];const Turn*t=T+s;
    for(int i=0;i<n;i++)SW[s+i]=0;
    if(VAL&&g%10==9)continue;
    for(int e=0;e<2;e++){double R[81][3]={{0}},W[81][3];float dd[80][2],aa[80][2];R[0][0]=1;
      for(int i=0;i<n;i++){const int m=t[i].m,op=2-m;for(int o=0;o<2;o++){const int h=o?1+m:0;double q,w,qe,we;
          if(m==e){q=qe=Q4[4*(s+i)+o]/255.;w=we=ost(&O,t+i,2+o);if(t[i].bag)qe=EPS+(1-2*EPS)*q;}else{q=qe=ost(&O,t+i,o);w=we=Q4[4*(s+i)+2+o]/255.;if(t[i].bag)we=EPS+(1-2*EPS)*w;}
          dd[i][o]=q;aa[i][o]=w;R[i+1][h]+=R[i][h]*(1-qe);R[i+1][op]+=R[i][h]*qe*we*2;}
        R[i+1][op]+=R[i][op];}
      W[n][0]=W[n][1]=W[n][2]=e?-G[g].s:G[g].s;
      for(int i=n-1;i>=0;i--){const int m=t[i].m,op=2-m;const double sm=m==e?1:-1;W[i][op]=W[i+1][op];
        for(int o=0;o<2;o++){const int h=o?1+m:0;const double va=2*W[i+1][op],vn=W[i+1][h],vd=aa[i][o]*va+(1-aa[i][o])*sm;
          if(o==(k0&1)&&t[i].bag){if(m==e&&k0<2){SW[s+i]=R[i][h];SY[s+i]=vd-vn;}else if(m!=e&&k0>=2){SW[s+i]=R[i][h]*dd[i][o];SY[s+i]=va-sm;}}
          W[i][h]=dd[i][o]*vd+(1-dd[i][o])*vn;}}}}
  return 0;}
static void samples(int k){KIND=k;Rg r[NT];for(int i=0;i<NT;i++)r[i]=(Rg){(int64_t)ng*i/NT,(int64_t)ng*(i+1)/NT};par(swork,r,sizeof*r);}
// ---- evaluation with the limit of 64
typedef struct{int lo,hi,sel;double n,s,s2,off[2][4],pub[2][15],pubd[2][15],ph[2][10],priA[2][24],stake[7],dg[2][3];}Ev;
static void*ework(void*a){Ev*E=a;for(int g=E->lo;g<E->hi;g++){if(E->sel&&g%10!=9)continue;const int n=G[g].n;const int64_t s=S[g];const Turn*t=T+s;double tot=0;
    for(int e=0;e<2;e++){double P[3][LV]={{0}},val=0;P[0][0]=1;
      for(int i=0;i<n;i++){const int m=t[i].m,op=2-m,me=m!=e;double add[LV]={0};const double sm=m==e?1:-1;
        for(int o=0;o<2;o++){const int h=o?1+m:0;double q,w;if(!me){q=Q4[4*(s+i)+o]/255.;w=ost(&O,t+i,2+o);}else{q=ost(&O,t+i,o);w=Q4[4*(s+i)+2+o]/255.;}
          for(int l=0;l<LV-1;l++){const double r=P[h][l];if(r==0)continue;if(t[i].bag&&!o)E->pubd[me][bpub[t[i].p]]+=r;const double f=r*q;if(f==0)continue;P[h][l]-=f;add[l+1]+=f*w;val+=f*(1-w)*sm*(1<<l);
            if(t[i].bag){E->off[me][o]+=f;E->off[me][2+o]+=f*w;if(!o){E->pub[me][bpub[t[i].p]]+=f;E->ph[me][bph[t[i].bag]]+=f;E->priA[me][bpri[t[i].x]]+=f;}}}}
        for(int l=1;l<LV;l++)P[op][l]+=add[l];}
      const int sg=e?-G[g].s:G[g].s;for(int h=0;h<3;h++)for(int l=0;l<LV;l++){val+=P[h][l]*sg*(1<<l);E->stake[l]+=P[h][l];}
      tot+=.5*val;}
    E->n++;E->s+=tot;E->s2+=tot*tot;}return 0;}
static Ev eval(int sel,int verb,const char*nm){static Ev e[NT];memset(e,0,sizeof e);for(int i=0;i<NT;i++){e[i].lo=(int64_t)ng*i/NT;e[i].hi=(int64_t)ng*(i+1)/NT;e[i].sel=sel;}par(ework,e,sizeof*e);
  for(int i=1;i<NT;i++){double*x=&e[0].n,*y=&e[i].n;for(size_t k=0;k<(sizeof(Ev)-offsetof(Ev,n))/8;k++)x[k]+=y[k];}
  Ev r=e[0];double m=r.s/r.n;printf("%s %s: %+.5f se %.5f (games %.0f)\n",nm,sel?"val":"all",m,sqrt((r.s2/r.n-m*m)/r.n),r.n);
  if(verb){double z=2*r.n;for(int w=0;w<2;w++){printf(" %s: first offers/game %.4f accepted %.4f | reoffers %.4f accepted %.4f\n",w?"opponent":"exploiter",r.off[w][0]/z,r.off[w][2]/r.off[w][0],r.off[w][1]/z,r.off[w][3]/r.off[w][1]);
      printf("  rate/pub ");for(int i=0;i<15;i++)printf(" %.3f",r.pub[w][i]/r.pubd[w][i]);printf("\n  share/ph ");for(int i=0;i<10;i++)printf(" %.3f",r.ph[w][i]/r.off[w][0]);printf("\n  share/x  ");for(int i=0;i<24;i++)printf(" %.3f",r.priA[w][i]/r.off[w][0]);printf("\n");}
    printf(" final stake");for(int i=0;i<7;i++)printf(" %.4f",r.stake[i]/z);printf("\n");}
  fflush(stdout);return r;}
// ---- features, one byte each
static inline uint8_t u8(double v){return v<0?0:v>255?255:(uint8_t)v;}
static inline void feat(int64_t j,int i,int acc,uint8_t*f){const Turn*t=T+j;const int v=acc?t->y:t->x,fl=acc?t->fy:t->fx;
  f[0]=t->p>>8;f[1]=v>>8;f[2]=u8(128+(v-(int)t->p)/300.);f[3]=t->bag;f[4]=(fl>>3&3)*2+(fl>>5&1);f[5]=acc?t->qy:t->qx;f[6]=u8((v-32768)/64.); // finer middle: .5 to .75
  f[7]=u8((v-39322)/80.); // .6 to .91
  f[8]=i>0?t[-1].p>>8:0;f[9]=i>0?u8(128+((int)t->p+t[-1].p-65535)/300.):128;f[10]=i>0?t[-1].bag-t->bag:0;
  f[11]=i>1?t[-2].p>>8:0;f[12]=i>1?t[-2].bag-t[-1].bag:0;f[13]=i>2?t[-3].p>>8:0;f[14]=i>2?t[-3].bag-t[-2].bag:0;f[15]=i;}
// ---- boosted trees
typedef struct{uint8_t f[NODES],b[NODES];int8_t leaf[NODES];float v[NODES];}Tree;
typedef struct{int nt;float base;Tree t[MAXT];}Gb;
static uint8_t*X[NF];static float*GY,*GW,*GP;static uint8_t*ND;static int64_t NN;static int FMASK;
static int DEPTH=6;
typedef struct{int th;double (*H)[256][2];int lv;Tree*tr;}HJ;static int HFL[NF],HNF;static pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;static int hnext;
static double(*HH)[64][256][2];static uint32_t SUBS;
static void*hwork(void*a){(void)a;for(;;){pthread_mutex_lock(&mu);int k=hnext++;pthread_mutex_unlock(&mu);if(k>=HNF)return 0;const uint8_t*x=X[HFL[k]];double(*h)[256][2]=HH[HFL[k]];memset(h,0,sizeof(double)*64*256*2);
    for(int64_t i=0;i<NN;i++){const int n=ND[i];if(n==255)continue;const double w=GW[i];double*c=h[n][x[i]];c[0]+=w*(GY[i]-GP[i]);c[1]+=w;}}}
static double predt(const Tree*t,const uint8_t*f){int n=0;while(!t->leaf[n])n=2*n+1+(f[t->f[n]]>t->b[n]);return t->v[n];}
static const Tree*WT;static int WF;
static void*ndwork(void*x){const int th=((Rg*)x)->lo;const Tree*t=WT;const int first=WF;const int64_t lo=NN*th/NT,hi=NN*(th+1)/NT;
  if(first>=0)for(int64_t i=lo;i<hi;i++){const int n=ND[i];if(n==255)continue;const int id=first+n;ND[i]=t->leaf[id]?254:2*n+(X[t->f[id]][i]>t->b[id]);if(ND[i]==254)ND[i]=255;}
  else for(int64_t i=lo;i<hi;i++){int n=0;while(!t->leaf[n])n=2*n+1+(X[t->f[n]][i]>t->b[n]);GP[i]+=t->v[n];}
  return 0;}
static void fit(Gb*g,int nt,double lr,double minw){double sw=0,sy=0;for(int64_t i=0;i<NN;i++)sw+=GW[i],sy+=(double)GW[i]*GY[i];g->base=sy/sw;g->nt=nt;for(int64_t i=0;i<NN;i++)GP[i]=g->base;
  HNF=0;for(int k=0;k<NF;k++)if(FMASK>>k&1)HFL[HNF++]=k;if(!HH)HH=malloc(sizeof(double)*NF*64*256*2);
  uint64_t z=88172645463325252ull;const double lam=minw/4;
  for(int it=0;it<nt;it++){Tree*t=g->t+it;memset(t,0,sizeof*t);double pw[NODES]={0},pg[NODES]={0};
    for(int64_t i=0;i<NN;i++){z^=z<<13;z^=z>>7;z^=z<<17;ND[i]=(z>>20)%100<SUBS?0:255;}
    for(int lv=0,first=0;lv<=DEPTH;first=2*first+1,lv++){const int cnt=1<<lv;
      if(lv==DEPTH){for(int n=0;n<cnt;n++)t->leaf[first+n]=1;break;}
      hnext=0;int d[NT];par(hwork,d,sizeof(int));
      for(int n=0;n<cnt;n++){const int id=first+n;if(id&&t->leaf[(id-1)/2]){t->leaf[id]=1;continue;}double G0=0,W0=0;for(int b=0;b<256;b++)G0+=HH[HFL[0]][n][b][0],W0+=HH[HFL[0]][n][b][1];
        if(!lv){pg[0]=G0;pw[0]=W0;}
        double best=1e-9;int bf=-1,bb=0;double bg=0,bw=0;for(int k=0;k<HNF;k++){const int f=HFL[k];double a=0,w=0;for(int b=0;b<255;b++){a+=HH[f][n][b][0];w+=HH[f][n][b][1];if(w<minw)continue;if(W0-w<minw)break;
              const double s=a*a/(w+lam)+(G0-a)*(G0-a)/(W0-w+lam)-G0*G0/(W0+lam);if(s>best)best=s,bf=f,bb=b,bg=a,bw=w;}}
        if(bf<0){t->leaf[id]=1;continue;}t->f[id]=bf;t->b[id]=bb;pg[2*id+1]=bg;pw[2*id+1]=bw;pg[2*id+2]=G0-bg;pw[2*id+2]=W0-bw;}
      WT=t;WF=first;{Rg q[NT];for(int i=0;i<NT;i++)q[i].lo=i;par(ndwork,q,sizeof*q);}}
    for(int n=0;n<NODES;n++)t->v[n]=lr*pg[n]/(pw[n]+lam);
    WT=t;WF=-1;{Rg q[NT];for(int i=0;i<NT;i++)q[i].lo=i;par(ndwork,q,sizeof*q);}}}
static void gather(int k){samples(k);NN=0;for(int64_t i=0;i<S[ng];i++)if(SW[i]>1e-3f)NN++;for(int f=0;f<NF;f++)if(FMASK>>f&1)X[f]=malloc(NN);GY=malloc(4*NN);GW=malloc(4*NN);GP=malloc(4*NN);ND=malloc(NN);int64_t c=0;uint8_t fv[NF];
  for(int g=0;g<ng;g++)for(int64_t j=S[g];j<S[g+1];j++)if(SW[j]>1e-3f){feat(j,j-S[g],k>>1,fv);for(int f=0;f<NF;f++)if(FMASK>>f&1)X[f][c]=fv[f];GY[c]=SY[j];GW[c++]=SW[j];}}
static void drop(void){for(int f=0;f<NF;f++)if(FMASK>>f&1)free(X[f]);free(GY);free(GW);free(GP);free(ND);}
static const Gb*AG;static int AK;static double THR=0;
static void*awork(void*a){Rg*r=a;uint8_t f[NF];for(int g=r->lo;g<r->hi;g++)for(int64_t j=S[g];j<S[g+1];j++){if(!T[j].bag){endfix(j);continue;}feat(j,j-S[g],AK>>1,f);double v=AG->base;for(int i=0;i<AG->nt;i++)v+=predt(AG->t+i,f);if(fabs(v)>THR)Q4[4*j+AK]=v>0?255:0;}return 0;}
static void apply(const Gb*g,int k){AG=g;AK=k;Rg r[NT];for(int i=0;i<NT;i++)r[i]=(Rg){(int64_t)ng*i/NT,(int64_t)ng*(i+1)/NT};par(awork,r,sizeof*r);}
static void svm(const char*fn,const Gb*m){FILE*f=fopen(fn,"wb");fwrite(m,sizeof(Gb),4,f);fclose(f);}
static int ldm(const char*fn,Gb*m){FILE*f=fopen(fn,"rb");if(!f)return 0;int r=fread(m,sizeof(Gb),4,f)==4;fclose(f);return r;}
// ---- approach 1: table of cells, change s_eq only where |mean gain| > z standard errors
static int TP,TV;static double *TS;
static inline int cell(const Turn*t,int k){const int v=k>>1?t->y:t->x;if(!TP)return(bph[t->bag]*NPUB+bpub[t->p])*NPRI+bpri[v];return(bph[t->bag]*TP+(int)t->p*TP/65536)*TV+(int)((int64_t)v*TV/65536);}
static void tab(const Strat*s,int rounds,double z,const char*out){const int nc=TP?10*TP*TV:10*NPUB*NPRI;TS=malloc(8*4*nc);double(*A)[4]=(void*)TS;int8_t*D=malloc(4*nc);
  FILE*f=fopen(out,"wb");int8_t*best=calloc(4,nc);(void)s;
  for(int r=0;r<rounds;r++)for(int k=0;k<4;k++){samples(k);memset(A,0,8*4*nc);int nch=0;
      for(int64_t j=0;j<S[ng];j++)if(SW[j]>0){double*a=A[cell(T+j,k)];const double w=SW[j],y=SY[j];a[0]+=w;a[1]+=w*y;a[2]+=w*w;a[3]+=w*w*y*y;}
      for(int c=0;c<nc;c++){double*a=A[c];int8_t q=0;if(a[0]>20){const double mu=a[1]/a[0],se=sqrt(fmax(a[3]-2*mu*0+0,1e-9))/a[0];if(fabs(mu)>z*se)q=mu>0?1:-1;}best[k*(size_t)nc+c]=q;nch+=q!=0;}
      for(int64_t j=0;j<S[ng];j++)if(T[j].bag){const int q=best[k*(size_t)nc+cell(T+j,k)];Q4[4*j+k]=q>0?255:q<0?0:(uint8_t)lrintf(255*ost(s,T+j,k));}
      printf("round %d kind %d cells decided %d of %d\n",r,k,nch,nc);}
  fwrite(&TP,4,1,f);fwrite(&TV,4,1,f);fwrite(best,4,nc,f);fclose(f);free(D);}
static void tabapply(const char*fn){size_t n;char*b=rd(fn,&n);memcpy(&TP,b,4);memcpy(&TV,b+4,4);const int nc=TP?10*TP*TV:10*NPUB*NPRI;int8_t*best=(int8_t*)b+8;for(int64_t j=0;j<S[ng];j++)if(T[j].bag)for(int k=0;k<4;k++){const int q=best[k*(size_t)nc+cell(T+j,k)];if(q)Q4[4*j+k]=q>0?255:0;}}
// ---- approach 2: spline regression of the gain, separately per bag phase and kind
enum{LF=84};
static int lfeat(int64_t j,int i,int k,double*f){const Turn*t=T+j;const double p=t->p/65535.,v=(k>>1?t->y:t->x)/65535.;const int fl=k>>1?t->fy:t->fx;int n=0;f[n++]=1;f[n++]=p;f[n++]=v;f[n++]=p*p;f[n++]=v*v;f[n++]=p*v;f[n++]=t->bag/50.;f[n++]=t->bag/50.*p;f[n++]=t->bag/50.*v;
  f[n++]=(fl>>3&3)>0;f[n++]=(fl>>3&3)>1;f[n++]=fl>>5&1;f[n++]=((fl>>3&3)>0)*v;f[n++]=(fl>>5&1)*v;f[n++]=(k>>1?t->qy:t->qx)/255.;
  for(int q=1;q<20;q++)f[n++]=fmax(0,p-q*.05);for(int q=1;q<20;q++)f[n++]=fmax(0,v-q*.05);for(int q=1;q<20;q++)f[n++]=v>=q*.05;
  const double b=i>0?1-t[-1].p/65535.:.5,c=i>1?t[-2].p/65535.:.5;f[n++]=b;f[n++]=c;f[n++]=(p-b)*p;f[n++]=i>0?(t[-1].bag-t->bag)/7.:0;f[n++]=i>1?(t[-2].bag-t[-1].bag)/7.:0;f[n++]=fabs(p-b);f[n++]=p>.5?p-b:0;f[n++]=i/20.;f[n++]=0;f[n++]=0;f[n++]=0;f[n++]=0;return n;}
static double(*LX)[LF][LF+1];typedef struct{int id,lo,hi;}LJ;
static void*lwork(void*a){LJ*r=a;double f[LF+8];double(*M)[LF][LF+1]=LX+10*r->id;for(int g=r->lo;g<r->hi;g++)for(int64_t j=S[g];j<S[g+1];j++)if(SW[j]>1e-3f){lfeat(j,j-S[g],KIND,f);double(*m)[LF+1]=M[bph[T[j].bag]];for(int u=0;u<LF;u++){const double w=SW[j]*f[u];if(w==0)continue;for(int v2=0;v2<=u;v2++)m[u][v2]+=w*f[v2];m[u][LF]+=w*SY[j];}}return 0;}
static double LC[4][10][LF];
static void*lapp(void*a){LJ*r=a;const int k=KIND;double f[LF+8];for(int g=r->lo;g<r->hi;g++)for(int64_t j=S[g];j<S[g+1];j++)if(T[j].bag){lfeat(j,j-S[g],k,f);double v=0;const double*c=LC[k][bph[T[j].bag]];for(int u=0;u<LF;u++)v+=c[u]*f[u];Q4[4*j+k]=v>0?255:0;}return 0;}
static void lapply(int k){KIND=k;LJ r[NT];for(int i=0;i<NT;i++)r[i]=(LJ){i,(int64_t)ng*i/NT,(int64_t)ng*(i+1)/NT};par(lapp,r,sizeof*r);}
static void lin(int k){samples(k);if(!LX)LX=malloc(sizeof(double)*NT*10*LF*(LF+1));memset(LX,0,sizeof(double)*NT*10*LF*(LF+1));LJ r[NT];for(int i=0;i<NT;i++)r[i]=(LJ){i,(int64_t)ng*i/NT,(int64_t)ng*(i+1)/NT};par(lwork,r,sizeof*r);
  for(int h=1;h<10;h++){static double M[LF][LF+1];for(int u=0;u<LF;u++)for(int v=0;v<=LF;v++){M[u][v]=0;for(int i=0;i<NT;i++)M[u][v]+=v==LF||v<=u?LX[10*i+h][u][v]:LX[10*i+h][v][u];}
    for(int u=0;u<LF;u++)M[u][u]+=u?30:1e-6;
    for(int u=0;u<LF;u++){double d=M[u][u];for(int v=u;v<=LF;v++)M[u][v]/=d;for(int q=0;q<LF;q++)if(q!=u){const double e=M[q][u];if(e==0)continue;for(int v=u;v<=LF;v++)M[q][v]-=e*M[u][v];}}
    for(int u=0;u<LF;u++)LC[k][h][u]=M[u][LF];}lapply(k);}
int main(int c,char**v){setbuf(stdout,0);
  const char*cmd=v[1];load(v[2]);lq(&OQ,v[3]);static Gb m[4];
  if(!strcmp(cmd,"st")){for(int i=4;i<c;i++){uint8_t*q;lq(&q,v[i]);memcpy(Q4,q,4*S[ng]);free(q);eval(0,i==4,v[i]);}return 0;}
  if(!strcmp(cmd,"eval")){static Strat s;for(int i=4;i<c;i++){setpol(&s);if(!ldm(v[i],m))continue;for(int k=0;k<4;k++)if(m[k].nt)apply(m+k,k);eval(0,1,v[i]);}return 0;}
  if(!strcmp(cmd,"abl")){static Strat s;if(!ldm(v[4],m))return 1;for(int i=5;i<c;i++){setpol(&s);for(const char*k=v[i];*k;k++)apply(m+*k-'0',*k-'0');eval(0,0,v[i]);}return 0;}
  if(!strcmp(cmd,"tab")){static Strat s;setpol(&s);VAL=atoi(v[8]);SY=malloc(4*S[ng]);SW=malloc(4*S[ng]);TP=atoi(v[5]);TV=TP;tab(&s,atoi(v[6]),atof(v[7]),v[4]);eval(VAL,0,"tab, training file");return 0;}
  if(!strcmp(cmd,"tabeval")){static Strat s;for(int i=4;i<c;i++){setpol(&s);tabapply(v[i]);eval(0,0,v[i]);}return 0;}
  if(!strcmp(cmd,"lin")){static Strat s;setpol(&s);VAL=atoi(v[6]);SY=malloc(4*S[ng]);SW=malloc(4*S[ng]);for(int r=0;r<atoi(v[5]);r++){for(int k=3;k>=0;k--)lin(k);eval(VAL,0,"lin, training file");}FILE*f=fopen(v[4],"wb");fwrite(LC,sizeof LC,1,f);fclose(f);return 0;}
  if(!strcmp(cmd,"lineval")){static Strat s;for(int i=4;i<c;i++){setpol(&s);size_t n;void*b=rd(v[i],&n);memcpy(LC,b,sizeof LC);for(int k=0;k<4;k++)lapply(k);eval(0,0,v[i]);}return 0;}
  if(!strcmp(cmd,"dump")){static Strat s;setpol(&s);if(!ldm(v[4],m))return 1;for(int k=0;k<4;k++)if(m[k].nt)apply(m+k,k);FILE*f=fopen(v[5],"wb");fwrite(Q4,4,S[ng],f);fclose(f);return 0;}
  if(!strcmp(cmd,"fit")){ // fit train opp in|- out featmask val kinds nt lr minw thr sub
    static Strat s;setpol(&s);if(strcmp(v[4],"-")&&ldm(v[4],m))for(int k=0;k<4;k++)if(m[k].nt)apply(m+k,k);
    FMASK=strtol(v[6],0,0);VAL=atoi(v[7]);const char*ks=v[8];int nt=atoi(v[9]);double lr=atof(v[10]),mw=atof(v[11]);THR=atof(v[12]);SUBS=atoi(v[13]);
    SY=malloc(4*S[ng]);SW=malloc(4*S[ng]);double t0=now();if(VAL)eval(1,0,"start");
    for(;*ks;ks++){int k=*ks-'0';gather(k);fit(m+k,nt,lr,mw);double sw=0,e0=0,e1=0;for(int64_t i=0;i<NN;i++){sw+=GW[i];e0+=GW[i]*GY[i]*GY[i];double d=GY[i]-GP[i];e1+=GW[i]*d*d;}
      printf("kind %d samples %lld weight %.0f var %.4f -> %.4f  %.0fs\n",k,(long long)NN,sw,e0/sw,e1/sw,now()-t0);drop();apply(m+k,k);if(VAL)eval(1,0,"after");svm(v[5],m);}
    return 0;}
  return 1;}
