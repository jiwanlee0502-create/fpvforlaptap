"""RTL8852A BB/RF bring-up for receive (ported from Linux rtw89: rtw8852a.c, rtw8852a_rfk.c, phy.c)."""
import os,time
from chip import Chip
from regs import R
import tbl
B=lambda n:1<<n
HERE=os.path.dirname(os.path.abspath(__file__))
class Radio(Chip):
    # ---- PHY registers (0x10000 + addr)
    def pr(s,a,mask=0xffffffff):
        v=s.r32(0x10000+a); return (v&mask)>>((mask&-mask).bit_length()-1)
    def pw(s,a,v): s.w32(0x10000+a,v)
    def pm(s,a,mask,v):
        if mask==0xffffffff: return s.pw(a,v)
        s.m32(0x10000+a,mask,v)
    def pset(s,a,b): s.set32(0x10000+a,b)
    def pclr(s,a,b): s.clr32(0x10000+a,b)
    def ppoll(s,a,mask,ms=20,want=None):
        t=time.time()+ms/1000
        while True:
            v=s.pr(a,mask)
            if (v if want is None else v==want): return True
            if time.time()>t: return False
    # ---- RF registers
    def rr(s,p,a,mask=0xfffff): return s.pr((0xc000,0xd000)[p]+((a&0xff)<<2),mask&0xfffff)
    def rw(s,p,a,mask,v):
        b=(0xc000,0xd000)[p]+((a&0xff)<<2)
        s.pm(b,mask&0xfffff,v)          # reads then writes unless the mask is all 32 bits
    def rfk(s,name):
        for k,a in tbl.rfk(name):
            if k=='WM': s.pm(*a)
            elif k=='WS': s.pset(*a)
            elif k=='WC': s.pclr(*a)
            elif k=='WRF': s.rw(*a)
            elif k in('DELAY','UDELAY'): time.sleep(a[0]/1e6)
            else: raise ValueError(k)
    # ---- bring-up
    def bb_on(s):
        s.w8(0x0002,s.r8(0x0002)|3); s.set32(0x02F0,B(15)|B(9)|B(7)|B(1)); s.w8(0x8040,s.r8(0x8040)|8)
    def bb_off(s):
        s.w8(0x0002,s.r8(0x0002)&~3); s.clr32(0x02F0,B(15)|B(9)|B(7)|B(1)); s.w8(0x8040,s.r8(0x8040)&~8)
    DLY={0xfe:.05,0xfd:.005,0xfc:.001,0xfb:50e-6,0xfa:5e-6,0xf9:1e-6}
    def load(s,name,wr):
        rows,_=tbl.select(tbl.reg2(name),s.rfe,s.cv)
        for a,d in rows:
            if a in s.DLY: time.sleep(s.DLY[a])
            elif d!=0xdeadbeef or name not in('bb','nctl'): wr(a,d)
        return len(rows)
    def phy_init(s,rfe=1,cv=2):
        s.rfe,s.cv=rfe,cv
        n=[s.load('bb',s.pw)]
        for p,t in ((0,'radioa'),(1,'radiob')): n.append(s.load(t,lambda a,d,p=p:s.rw(p,a,0xfffff,d)))
        # bb_sethw (cut C)
        s.pclr(R.R_P0_EN_SOUND_WO_NDP,R.B_P0_EN_SOUND_WO_NDP); s.pclr(R.R_P1_EN_SOUND_WO_NDP,R.B_P1_EN_SOUND_WO_NDP)
        s.pset(R.R_RSTB_WATCH_DOG,R.B_P0_RSTB_WATCH_DOG); s.pw(R.R_BRK_ASYNC_RST_EN_1,0x864FA000)
        s.pw(R.R_BRK_ASYNC_RST_EN_2,0x43F); s.pw(R.R_BRK_ASYNC_RST_EN_3,0x7FFF)
        s.pset(R.R_SPOOF_ASYNC_RST,R.B_SPOOF_ASYNC_RST); s.pset(R.R_P0_TXPW_RSTB,R.B_P0_TXPW_RSTB_MANON)
        s.pset(R.R_P1_TXPW_RSTB,R.B_P1_TXPW_RSTB_MANON); s.pset(R.R_PLCP_HISTOGRAM,R.B_STS_PARSING_TIME)
        s.pm(R.R_CFO_TRK0,R.B_CFO_TRK_MSK,0x1f); s.pm(R.R_CFO_TRK1,R.B_CFO_TRK_MSK,0x0c)
        s.pm(R.R_MAC_SEL,R.B_MAC_SEL_MOD,0); s.pclr(R.R_NDP_BRK0,R.B_NDP_RU_BRK); s.pset(R.R_NDP_BRK1,R.B_NDP_RU_BRK)
        # rf nctl (calibration engine)
        s.pset(R.R_IOQ_IQK_DPK,3); s.pset(R.R_GNT_BT_WGT_EN,1); s.pset(R.R_P0_PATH_RST,0x8000000); s.pset(R.R_P1_PATH_RST,0x8000000)
        s.pw(R.R_NCTL_CFG,8); s.nctl_ok=s.ppoll(0x8080,0xffffffff,50,4)
        n.append(s.load('nctl',s.pw)); return n
    # ---- channel (bw: 20/40/80)
    def set_ch(s,ch,bw=40):
        s.ch,s.bw=ch,bw
        for p in(0,1):
            v=(s.rr(p,0x18)&~0x303ff)|ch|(B(16)|B(8) if ch>14 else 0)
            s.rw(p,0x18,0xfffff,v)
        g2=1 if ch<=14 else 0
        s.pm(R.R_PATH0_TIA_ERR_G1,R.B_PATH0_TIA_ERR_G1_SEL,g2); s.pm(R.R_P1_MODE,R.B_P1_MODE_SEL,g2)
        sco=51 if ch<=38 else 50 if ch<=58 else 49 if ch<=64 else 48 if ch<=102 else 47 if ch<=126 else 46 if ch<=151 else 45
        s.pm(R.R_FC0_BW,R.B_FC0_BW_INV,sco); s.pm(R.R_BANDEDGE,R.B_BANDEDGE_EN,g2)
        s.pm(R.R_FC0_BW,R.B_FC0_BW_SET,{20:0,40:1,80:2}[bw]); s.pm(R.R_CHBW_MOD,R.B_CHBW_MOD_SBW,0)
        s.pm(R.R_CHBW_MOD,R.B_CHBW_MOD_PRICH,0)
        for p,adc,wb in((0,0x12d0,0x12ec),(1,0x32d0,0x32ec)):
            s.pm(adc,0x6000,0); s.pm(wb,0x30,2)
            s.rw(p,0x18,0xfffff,(s.rr(p,0x18)&~0xC00)|{20:0xC00,40:0x800,80:0x400}[bw])
        s.pm(R.R_RXCCA,R.B_RXCCA_DIS,1)
        s.pset(R.R_P0_TSSI_TRK,R.B_P0_TSSI_TRK_EN); s.pset(R.R_P1_TSSI_TRK,R.B_P1_TSSI_TRK_EN)
        s.bb_rst()
        s.pclr(R.R_P0_TSSI_TRK,R.B_P0_TSSI_TRK_EN); s.pclr(R.R_P1_TSSI_TRK,R.B_P1_TSSI_TRK_EN)
        s.pm(R.R_P0_NBIIDX,R.B_P0_NBIIDX_NOTCH_EN,0); s.pm(R.R_P1_NBIIDX,R.B_P1_NBIIDX_NOTCH_EN,0)
        s.pm(R.R_SEG0CSI_EN,R.B_SEG0CSI_EN,0); s.pm(R.R_MAC_PIN_SEL,R.B_CH_IDX_SEG0,ch)
        s.bb_rst()
    def bb_rst(s):
        for v in(1,0,1): s.pm(R.R_RSTB_ASYNC,R.B_RSTB_ASYNC_ALL,v)
    # ---- calibrations that matter for receive
    def rck(s,p):
        r5=s.rr(p,R.RR_RSV1); s.rw(p,R.RR_RSV1,R.RR_RSV1_RST,0); s.rw(p,R.RR_MOD,R.RR_MOD_MASK,R.RR_MOD_V_RX)
        s.rw(p,R.RR_RCKC,0xfffff,0x240)
        t=time.time()+.02
        while not s.rr(p,0x1c,B(3)) and time.time()<t: pass
        ca=s.rr(p,R.RR_RCKC,R.RR_RCKC_CA); s.rw(p,R.RR_RCKC,0xfffff,ca); s.rw(p,R.RR_RCKO,R.RR_RCKO_OFF,4)
        s.rw(p,R.RR_RFC,R.RR_RFC_CKEN,1); s.rw(p,R.RR_RFC,R.RR_RFC_CKEN,0); s.rw(p,R.RR_RSV1,0xfffff,r5); return ca
    def addck(s):
        m=[s.rr(p,R.RR_MOD) for p in(0,1)]
        s.rfk('rtw8852a_rfk_afe_init_defs'); ok=[]
        for p in(0,1): s.rw(p,R.RR_RSV1,R.RR_RSV1_RST,0)
        for p in(0,1): s.rw(p,R.RR_MOD,0xfffff,0x30001)
        for p,x,done in((0,'a',0x1e00),(1,'b',0x3e00)):
            s.rfk('rtw8852a_rfk_addck_reset_defs_'+x); s.rfk('rtw8852a_rfk_check_addc_defs_'+x)
            s.rfk('rtw8852a_rfk_addck_trigger_defs_'+x); ok.append(s.ppoll(done,1,50))
            s.rfk('rtw8852a_rfk_check_addc_defs_'+x); s.rfk('rtw8852a_rfk_addck_restore_defs_'+x)
        # back up the result and load it back as a fixed value
        s.addck_d=[]
        for p in(0,1):
            o=0x2000*p
            s.pclr(R.R_S0_RXDC2+o,R.B_S0_RXDC2_SEL)
            q,i=s.pr(R.R_S0_ADDCK+o,R.B_S0_ADDCK_Q),s.pr(R.R_S0_ADDCK+o,R.B_S0_ADDCK_I); s.addck_d.append((q,i))
            s.pm(R.R_S0_RXDC+o,R.B_S0_RXDC_I,q); s.pm(R.R_S0_RXDC2+o,R.B_S0_RXDC2_Q2,i>>6); s.pm(R.R_S0_RXDC+o,R.B_S0_RXDC_Q,i&0x3f)
            s.pset(R.R_S0_RXDC2+o,R.B_S0_RXDC2_MEN)
        for p in(0,1): s.rw(p,R.RR_MOD,0xfffff,m[p]); s.rw(p,R.RR_RSV1,R.RR_RSV1_RST,1)
        return ok
    def rx_dck(s,afe=True):
        for p in(0,1):
            o=p<<13; r5=s.rr(p,R.RR_RSV1); fine=s.rr(p,R.RR_DCK,R.RR_DCK_FINE)
            s.rw(p,R.RR_RSV1,R.RR_RSV1_RST,0); s.rw(p,R.RR_DCK,R.RR_DCK_FINE,0); s.rw(p,R.RR_MOD,R.RR_MOD_MASK,R.RR_MOD_V_RX)
            ori=s.pr(R.R_P0_RXCK+o)
            if afe:
                s.pset(R.R_P0_NRBW+o,R.B_P0_NRBW_DBG); s.pset(R.R_P0_RXCK+o,R.B_P0_RXCK_ON); s.pm(R.R_P0_RXCK+o,R.B_P0_RXCK_VAL,3)
                s.pset(R.R_S0_RXDC2+o,R.B_S0_RXDC2_MEN); s.pm(R.R_S0_RXDC2+o,R.B_S0_RXDC2_AVG,3)
                s.pm(R.R_ANAPAR_PW15,R.B_ANAPAR_PW15_H,3); s.pclr(R.R_ANAPAR,R.B_ANAPAR_ADCCLK); s.pclr(R.R_ANAPAR,R.B_ANAPAR_FLTRST)
                s.pset(R.R_ANAPAR,R.B_ANAPAR_FLTRST); s.pm(R.R_ANAPAR,R.B_ANAPAR_CRXBB,1)
            s.rw(p,R.RR_DCK2,R.RR_DCK2_CYCLE,0x3f); s.rw(p,R.RR_DCK1,R.RR_DCK1_SEL,int(afe))
            s.rw(p,R.RR_DCK,R.RR_DCK_LV,0); s.rw(p,R.RR_DCK,R.RR_DCK_LV,1); time.sleep(.0012); s.rw(p,R.RR_DCK,R.RR_DCK_LV,0)
            if afe: s.pclr(R.R_P0_NRBW+o,R.B_P0_NRBW_DBG); s.pw(R.R_P0_RXCK+o,ori)
            s.rw(p,R.RR_DCK,R.RR_DCK_FINE,fine); s.rw(p,R.RR_RSV1,0xfffff,r5)
    def radio_up(s,ch=161,bw=40):
        s.up(); s.bb_off(); s.bb_on()
        n=s.phy_init(); c=[s.rck(0),s.rck(1)]; a=s.addck(); s.rx_dck(); s.set_ch(ch,bw); s.rx_dck()
        return n,c,a
if __name__=='__main__':
    miss=set(); import re
    for m in re.findall(r'\bR\.(\w+)',open(__file__).read()):
        if not hasattr(R,m): miss.add(m)
    print('missing',miss)
