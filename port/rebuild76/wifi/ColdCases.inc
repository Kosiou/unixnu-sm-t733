static Bus coldFixture(){
    Bus b;
    b.asidPneZero=true;
    b.tbi=0x60;
    b.reg[0x84010]=0x38071;
    b.reg[0x84030]=0x80802520;
    b.reg[0x1028]=0;
    b.reg[cb+32]=0x1234ffff00000213ULL;
    b.reg[cb+40]=0x4321abcd00000017ULL;
    return b;
}
static void coldTests(){
    Bus b=coldFixture();
    ColdBank cold;
    WlanContext ctx;
    assert(!ctx.available(b) && !b.writes);
    assert(cold.prepare(b) && cold.step==10 && cold.retired(b));
    assert(!cold.prepare(b) && b.writes==9);
    auto baseline=b.reg;
    assert(ctx.attach(b,root)==root && ctx.healthy(b) && !cold.retired(b));
    assert(ctx.detach(b,root,true) && cold.retired(b) && baseline==b.reg);
    for(unsigned bits:{0u,0x20u,0x40u,0xe0u}){
        Bus x=coldFixture();
        x.tbi=bits;
        ColdBank c;
        assert(!c.prepare(x) && c.step==4 && c.diff==(0x60^bits) && x.writes==4);
    }
    for(unsigned j=0;j<32;++j){
        Bus x=coldFixture();
        x.reg[0x84010]^=1u<<j;
        ColdBank d;
        assert(!d.prepare(x) && !x.writes);
        Bus y=coldFixture();
        ColdBank e;
        assert(e.prepare(y));
        y.reg[cb+16]^=1u<<j;
        assert(!e.retired(y));
    }
    for(unsigned i=1;i<=9;i++){
        for(unsigned mode=0;mode<3;mode++){
            Bus x=coldFixture();
            ColdBank d;
            if(mode==0)x.drop=i;
            if(mode==1)x.damage=i;
            if(mode==2)x.lost=i;
            assert(!d.prepare(x) && d.step==i && !d.retired(x) && x.writes==i);
            assert(!x.reg[smr] && !(x.reg[cb]&1) && !d.prepare(x));
        }
    }
    for(unsigned off:{0x1028u,0x1828u,cb,cb+32,cb+40,cb+48,cb+0x58,cb+0x7f4,0x48u,0x84000u}){
        Bus x=coldFixture();
        ColdBank d;
        x.reg.at(off)=off==cb+0x58?2:!x.reg.at(off);
        assert(!d.prepare(x) && !x.writes);
    }
    for(unsigned i=0;i<77;i++){
        Bus x=coldFixture();
        ColdBank d;
        x.reg.at(0xc00+i*4)=10;
        assert(!d.prepare(x) && !x.writes);
    }
    for(unsigned i=0;i<6;i++){
        Bus x=coldFixture();
        ColdBank d;
        x.reg[cb+40]=i==0?~0ULL:i==1?x.reg[cb+32]:i==2?root:i==3?(11ULL<<48)|root:
            i==4?0x1234ffff00000000ULL:0x1234000000000001ULL;
        assert(!d.prepare(x) && !x.writes);
    }
    for(unsigned i=0;i<9;i++){
        Bus x=coldFixture();
        ColdBank d;
        assert(d.prepare(x));
        unsigned off[]={cb,0x1828,0x1028,cb+16,cb+48,cb+32,cb+40,cb+56,cb+60};
        x.reg[off[i]]^=0x80;
        assert(!d.retired(x) && x.writes==9);
    }
    printf("PASS exclusive cold bank S1 baseline, 77 route conflicts, 27 write failures, retirement and TTBR rejection\n");
}
