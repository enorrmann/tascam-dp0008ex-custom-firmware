/* Decompiled from DP008E22_image.bin (68000:BE:32:Coldfire) */

/* ---- 00000000 ---- */

/* WARNING: Control flow encountered bad instruction data */

void FUN_00000000(void)

{
                    /* WARNING: Bad instruction - Truncating control flow here */
  halt_baddata();
}


/* ---- 0000a720 ---- */

/* WARNING: Control flow encountered bad instruction data */

void FUN_0000a720(void)

{
                    /* WARNING: Bad instruction - Truncating control flow here */
  halt_baddata();
}


/* ---- 0009566c ---- */

/* WARNING: Control flow encountered bad instruction data */

void FUN_0009566c(void)

{
                    /* WARNING: Bad instruction - Truncating control flow here */
  halt_baddata();
}


/* ---- 00095720 ---- */

/* WARNING: Control flow encountered bad instruction data */

void FUN_00095720(void)

{
                    /* WARNING: Bad instruction - Truncating control flow here */
  halt_baddata();
}


/* ---- 000957e8 ---- */

/* WARNING: Control flow encountered bad instruction data */

void FUN_000957e8(void)

{
                    /* WARNING: Bad instruction - Truncating control flow here */
  halt_baddata();
}


/* ---- 00095800 ---- */

/* WARNING: Control flow encountered bad instruction data */

void FUN_00095800(void)

{
                    /* WARNING: Bad instruction - Truncating control flow here */
  halt_baddata();
}


/* ---- ffe00040 ---- */

/* WARNING: This function may have set the stack pointer */
/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void vec1_handler(void)

{
  _DAT_a0017ffc = 0xffe00074;
  FUN_ffe01454();
  _DAT_a0017ffc = 0xffe0007a;
  FUN_ffe01428();
  _DAT_a0017ffc = 0xffe00080;
  FUN_ffe013a0();
  _DAT_a0017ffc = 0xffe00086;
  FUN_ffe01300();
  _DAT_a0017ffc = 0xffe0008c;
  FUN_ffe01220();
  _DAT_a0017ffc = 0xffe00092;
  FUN_ffe020a4();
  FUN_ffe03010();
  return;
}


/* ---- ffe0009e ---- */

void vec13_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000a4 ---- */

void vec2_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000aa ---- */

void vec3_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000b0 ---- */

void vec4_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000b6 ---- */

void vec5_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000bc ---- */

void vec8_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000c2 ---- */

void vec10_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000c8 ---- */

void vec11_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000ce ---- */

void vec14_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe000d4 ---- */

void vec15_handler(void)

{
  do {
                    /* WARNING: Do nothing block with infinite loop */
  } while( true );
}


/* ---- ffe0102c ---- */

undefined * FUN_ffe0102c(void)

{
  Ram80000460 = 0x380f0f;
  return &DAT_00380f0f;
}


/* ---- ffe01040 ---- */

void FUN_ffe01040(void)

{
  byte bVar1;
  ushort uVar2;
  undefined1 uVar3;
  
  while( true ) {
    DAT_80000444 = 0x16;
    DAT_80000440 = 0xa0;
    uVar2 = DAT_8000044c;
    if ((uVar2 & 0x20) == 0) break;
    DAT_80000448 = 0;
    DAT_80000448 = 0xa0;
    uVar3 = DAT_80000450;
    uVar3 = DAT_80000450;
    DAT_8000044c._0_1_ = 0;
    DAT_80000448 = 0;
  }
  bVar1 = DAT_80000448;
  DAT_80000448 = bVar1 | 0x80;
  bVar1 = DAT_80000448;
  DAT_80000448 = bVar1 | 0x30;
  return;
}


/* ---- ffe01090 ---- */

void FUN_ffe01090(void)

{
  DAT_400001d4 = 3;
  DAT_400001c4 = 0xdd;
  DAT_400001c0 = 7;
  DAT_400001d8 = 0;
  DAT_400001dc = 6;
  DAT_400001c8 = 0;
  return;
}


/* ---- ffe0111c ---- */

void FUN_ffe0111c(void)

{
  return;
}


/* ---- ffe011dc ---- */

void FUN_ffe011dc(void)

{
  uint uVar1;
  int iVar2;
  
  iVar2 = 3000;
  do {
    uVar1 = DAT_800000b4;
    DAT_800000b4 = uVar1 & 0xfffffffd;
    iVar2 = iVar2 + -1;
  } while (iVar2 != 0);
  iVar2 = 200;
  do {
    uVar1 = DAT_800000b4;
    DAT_800000b4 = uVar1 | 2;
    iVar2 = iVar2 + -1;
  } while (iVar2 != 0);
  iVar2 = 15000;
  do {
    uVar1 = DAT_800000b4;
    DAT_800000b4 = uVar1 & 0xfffffffd;
    iVar2 = iVar2 + -1;
  } while (iVar2 != 0);
  uVar1 = DAT_800000b4;
  DAT_800000b4 = uVar1 & 0xfffffffd;
  return;
}


/* ---- ffe01220 ---- */

undefined4 FUN_ffe01220(void)

{
  return 0x81000500;
}


/* ---- ffe012c0 ---- */

bool FUN_ffe012c0(void)

{
  return DAT_00440000 == 0x12345678;
}


/* ---- ffe012dc ---- */

void FUN_ffe012dc(void)

{
  DAT_00440000 = 0;
  return;
}


/* ---- ffe01300 ---- */

void FUN_ffe01300(void)

{
  uint uVar1;
  char cVar2;
  int extraout_A1;
  
  DAT_8000000c = 0xd09f79f7;
  DAT_80000004 = 0x380;
  DAT_80000008 = 0xdf03efa9;
  DAT_800000bc = 0x23f70f2;
  cVar2 = FUN_ffe012c0();
  if (cVar2 == '\0') {
    *(undefined4 *)(extraout_A1 + 0xb4) = 0x28200c0;
    *(undefined4 *)(extraout_A1 + 0xb8) = 0x34e52f0;
  }
  else {
    *(undefined4 *)(extraout_A1 + 0xb4) = 0x28000c0;
    *(undefined4 *)(extraout_A1 + 0xb8) = 0x34e52f0;
  }
  uVar1 = DAT_800000bc;
  DAT_800000bc = uVar1 | 0x80000000;
  return;
}


/* ---- ffe013a0 ---- */

/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void FUN_ffe013a0(void)

{
  uint uVar1;
  
  _DAT_40000100 = 0x8244;
  _DAT_4000010c = &DAT_007c0001;
  _DAT_00080000 = 0xa596;
  uVar1 = 0;
  do {
    uVar1 = uVar1 + 1;
  } while (uVar1 < 10);
  uVar1 = 0;
  do {
    uVar1 = uVar1 + 1;
  } while (uVar1 < 2000);
  _DAT_40000108 = 0xa264;
  _DAT_00000800 = 0xa596;
  return;
}


/* ---- ffe01428 ---- */

/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void FUN_ffe01428(void)

{
  _DAT_40000080 = 0xffe0;
  _DAT_4000008a = 0x2980;
  _DAT_40000084 = &DAT_001f0021;
  return;
}


/* ---- ffe01454 ---- */

uint FUN_ffe01454(void)

{
  uint uVar1;
  
  DAT_80000180 = 0x12dbcc71;
  do {
    uVar1 = DAT_80000180;
  } while ((uVar1 & 0x80000000) == 0);
  return uVar1 & 0x80000000;
}


/* ---- ffe014c8 ---- */

uint FUN_ffe014c8(void)

{
  uint uVar1;
  
  uVar1 = DAT_80000004;
  DAT_80000004 = uVar1 & 0x7fffffff;
  return uVar1 & 0x7fffffff;
}


/* ---- ffe014e0 ---- */

uint FUN_ffe014e0(void)

{
  uint uVar1;
  
  uVar1 = DAT_80000004;
  DAT_80000004 = uVar1 | 0x80000000;
  return uVar1 | 0x80000000;
}


/* ---- ffe014f8 ---- */

void FUN_ffe014f8(undefined1 *param_1,undefined1 *param_2,int param_3)

{
  if (param_3 != 0) {
    do {
      *param_1 = *param_2;
      param_3 = param_3 + -1;
      param_2 = param_2 + 1;
      param_1 = param_1 + 1;
    } while (param_3 != 0);
  }
  return;
}


/* ---- ffe01518 ---- */

/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void FUN_ffe01518(void)

{
  _DAT_40000404 = 0x101;
  _DAT_40000400 = 0xa304;
  _DAT_40000410 = 0x20;
  _DAT_40000414 = 32000;
  return;
}


/* ---- ffe01544 ---- */

/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void FUN_ffe01544(void)

{
  int iVar1;
  
  _DAT_40000404 = 0x101;
  _DAT_40000400 = 0x8304;
  _DAT_40000410 = 0x20;
  iVar1 = 0x10;
  do {
    _DAT_40000414 = 32000;
    iVar1 = iVar1 + -1;
  } while (iVar1 != 0);
  return;
}


/* ---- ffe01578 ---- */

/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

undefined4 FUN_ffe01578(int param_1)

{
  while ((_DAT_4000040c & 1) == 0) {
    while (param_1 != 0) {
      param_1 = param_1 + -1;
      if ((_DAT_4000040c & 1) != 0) goto LAB_ffe01592;
    }
  }
LAB_ffe01592:
  _DAT_4000040c = _DAT_4000040c | 1;
  return 0;
}


/* ---- ffe015c0 ---- */

/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void FUN_ffe015c0(byte param_1,undefined2 *param_2)

{
  uint uVar1;
  
  _DAT_40000408 = (ushort)param_1 * 0x100 - 0x100 | 0x1000;
  _DAT_40000410 = 0;
  uVar1 = (uint)param_1;
  if (param_1 != 0) {
    do {
      _DAT_40000414 = *param_2;
      uVar1 = uVar1 - 1;
      param_2 = param_2 + 1;
    } while (uVar1 != 0);
  }
  _DAT_40000404 = _DAT_40000404 | 0x8000;
  return;
}


/* ---- ffe0161c ---- */

uint FUN_ffe0161c(char param_1)

{
  uint uVar1;
  
  if (param_1 == '\0') {
    uVar1 = DAT_80000004;
    uVar1 = uVar1 & 0xbfffffff;
    DAT_80000004 = uVar1;
  }
  else {
    uVar1 = DAT_80000004;
    uVar1 = uVar1 | 0x40000000;
    DAT_80000004 = uVar1;
  }
  return uVar1;
}


/* ---- ffe01660 ---- */

void FUN_ffe01660(undefined1 param_1)

{
  if (DAT_a0004a54 != '\0') {
    FUN_ffe0161c(param_1);
    FUN_ffe01544();
    FUN_ffe015c0(DAT_a0004a54,&DAT_a0004a58);
    FUN_ffe01578(0);
    DAT_a0004a54 = '\0';
  }
  return;
}


/* ---- ffe016b0 ---- */

/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void FUN_ffe016b0(byte param_1,undefined1 param_2)

{
  FUN_ffe0161c(param_2);
  _DAT_a0004a58 = (ushort)param_1;
  FUN_ffe01518();
  FUN_ffe015c0(1,&DAT_a0004a58);
  FUN_ffe01578(0);
  return;
}


/* ---- ffe016fc ---- */

void FUN_ffe016fc(undefined2 param_1,undefined1 param_2)

{
  *(undefined2 *)(&DAT_a0004a58 + (uint)DAT_a0004a54 * 2) = param_1;
  DAT_a0004a54 = DAT_a0004a54 + 1;
  if (DAT_a0004a54 == '\x10') {
    FUN_ffe0161c(param_2);
    FUN_ffe01544();
    FUN_ffe015c0(0x10,&DAT_a0004a58);
    FUN_ffe01578(0);
    DAT_a0004a54 = '\0';
  }
  return;
}


/* ---- ffe01768 ---- */

undefined4 FUN_ffe01768(byte param_1)

{
  FUN_ffe016b0((param_1 & 7) + 0xb0,0);
  return 0;
}


/* ---- ffe01790 ---- */

undefined4 FUN_ffe01790(byte param_1)

{
  FUN_ffe016fc(param_1 & 0xf | ((int)(param_1 & 0xf0) >> 4) * 0x100 + 0x1000U,0);
  FUN_ffe01660(0);
  return 0;
}


/* ---- ffe017d4 ---- */

undefined4 FUN_ffe017d4(void)

{
  uint uVar1;
  int iVar2;
  
  uVar1 = 0;
  do {
    *(undefined4 *)(&DAT_a0004654 + uVar1 * 4) = 0;
    uVar1 = uVar1 + 1;
  } while (uVar1 < 0x100);
  uVar1 = 0;
  do {
    FUN_ffe01768(uVar1 & 0xff);
    FUN_ffe01790(0);
    iVar2 = 0x42;
    do {
      FUN_ffe016fc(0,1);
      iVar2 = iVar2 + -1;
    } while (iVar2 != 0);
    FUN_ffe01660(1);
    uVar1 = uVar1 + 1;
  } while (uVar1 < 8);
  return 0;
}


/* ---- ffe01834 ---- */

undefined4 FUN_ffe01834(ushort param_1,ushort param_2,ushort param_3,ushort param_4,int param_5)

{
  uint uVar1;
  undefined4 uVar2;
  uint uVar3;
  uint uVar4;
  undefined4 unaff_D2;
  uint uVar5;
  uint uVar6;
  uint uVar7;
  uint unaff_D6;
  uint uVar8;
  uint uVar9;
  uint *puVar10;
  uint uVar11;
  uint uVar12;
  uint *puVar13;
  uint *puVar14;
  byte local_7;
  
  uVar7 = (int)(uint)param_2 >> 3;
  uVar5 = CONCAT31((int3)((uint)unaff_D2 >> 8),(char)uVar7);
  puVar14 = (uint *)(param_5 + (uint)(param_1 >> 5) * 4 + (uVar7 & 0xff) * 0x80);
  local_7 = 0x20 - ((char)param_3 + 1U & 0x1f);
  if (local_7 == 0x20) {
    local_7 = 0;
  }
  uVar1 = ((uint)(param_3 >> 5) - (uint)(param_1 >> 5)) + 1;
  uVar7 = uVar7 & 0xff;
  if (uVar7 <= ((int)(uint)param_4 >> 3 & 0xffU)) {
    do {
      uVar2 = FUN_ffe01768(uVar7 & 0xff);
      FUN_ffe01790(CONCAT31((int3)((uint)uVar2 >> 8),(byte)param_1) + 4);
      uVar6 = 0x80000000 >> ((byte)param_1 & 0x1f);
      uVar9 = 0;
      uVar12 = 0x20 - ((byte)param_1 & 0x1f);
      uVar11 = 0;
      puVar13 = puVar14;
      if ((uVar1 & 0xff) != 0) {
        do {
          if (uVar11 == (uVar1 & 0xff) - 1) {
            uVar9 = (uint)local_7;
          }
          unaff_D6 = 0;
          for (; uVar9 < uVar12; uVar12 = uVar12 - 1) {
            if ((char)unaff_D6 == '\0') {
              uVar8 = 1;
              uVar4 = 8;
              uVar5 = unaff_D6;
              puVar10 = puVar13;
              do {
                if ((uVar6 & *puVar10) != 0) {
                  uVar5 = 1 << (uVar4 & 0x3f) | uVar5;
                }
                puVar10 = puVar10 + 4;
                uVar4 = uVar4 + 1;
              } while (uVar4 < 0x10);
            }
            else {
              uVar8 = 0;
              uVar4 = 0;
              puVar10 = puVar13;
              do {
                uVar3 = uVar6 & *puVar10;
                if (uVar3 != 0) {
                  uVar3 = 1 << (uVar4 & 0x3f);
                  uVar5 = uVar3 | uVar5;
                }
                puVar10 = puVar10 + 4;
                uVar4 = uVar4 + 1;
              } while (uVar4 < 8);
              FUN_ffe016fc(CONCAT22((short)(uVar3 >> 0x10),(short)uVar5),1);
            }
            uVar6 = uVar6 >> 1;
            unaff_D6 = uVar8;
          }
          if ((char)unaff_D6 != '\0') {
            FUN_ffe01660(1);
            FUN_ffe016b0((int)(uVar5 & 0xffff) >> 8,1);
          }
          puVar13 = puVar13 + 1;
          uVar12 = 0x20;
          uVar6 = 0x80000000;
          uVar11 = uVar11 + 1;
        } while (uVar11 < (uVar1 & 0xff));
      }
      if ((char)unaff_D6 == '\0') {
        FUN_ffe01660(1);
      }
      puVar14 = puVar14 + 0x20;
      uVar7 = uVar7 + 1;
    } while (uVar7 <= ((int)(uint)param_4 >> 3 & 0xffU));
  }
  return 0;
}


/* ---- ffe019d8 ---- */

void FUN_ffe019d8(char param_1)

{
  uint uVar1;
  
  uVar1 = 0;
  do {
    FUN_ffe014f8(uVar1 * 0x10 + -0x5fffb868,&DAT_ffe01a90 + uVar1 * 9,9);
    uVar1 = uVar1 + 1;
  } while (uVar1 < 8);
  uVar1 = 0;
  do {
    FUN_ffe014f8(uVar1 * 0x10 + -0x5fffb7c6,
                 &DAT_ffe01ad8 + uVar1 * 5 + (uint)(byte)(param_1 - 1) * 0x28,5);
    uVar1 = uVar1 + 1;
  } while (uVar1 < 8);
  FUN_ffe01834(0,0,0x7f,0x3f,&DAT_a0004654);
  return;
}


/* ---- ffe020a4 ---- */

undefined4 FUN_ffe020a4(void)

{
  uint uVar1;
  
  uVar1 = 0;
  do {
    *(undefined4 *)(&DAT_a0004654 + uVar1 * 4) = 0;
    uVar1 = uVar1 + 1;
  } while (uVar1 < 0x200);
  FUN_ffe014e0();
  uVar1 = 0;
  do {
    uVar1 = uVar1 + 1;
  } while (uVar1 < 0x50);
  FUN_ffe014c8();
  uVar1 = 0;
  do {
    uVar1 = uVar1 + 1;
  } while (uVar1 < 0x1e);
  FUN_ffe014e0();
  uVar1 = 0;
  do {
    uVar1 = uVar1 + 1;
  } while (uVar1 < 0x28);
  FUN_ffe016b0(0xa2,0);
  FUN_ffe016b0(0xa1,0);
  FUN_ffe016b0(0xc0,0);
  FUN_ffe016b0(0x24,0);
  FUN_ffe016b0(0x81,0);
  FUN_ffe016b0(0,0);
  FUN_ffe016b0(0x2f,0);
  FUN_ffe016b0(0xf8,0);
  FUN_ffe016b0(0,0);
  FUN_ffe016b0(0xaf,0);
  FUN_ffe016b0(0x40,0);
  FUN_ffe017d4();
  return 0;
}


/* ---- ffe03010 ---- */

/* WARNING: Removing unreachable block (ram,0xffe033ae) */
/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void FUN_ffe03010(void)

{
  byte bVar1;
  uint uVar2;
  int iVar3;
  undefined4 unaff_D6;
  undefined4 unaff_D7;
  uint uVar4;
  int *piVar5;
  int *piVar6;
  int iVar7;
  int *piVar8;
  undefined4 unaff_A2;
  undefined4 unaff_A3;
  undefined4 unaff_A4;
  byte *pbVar9;
  
  DAT_004109bc = 0;
  DAT_004109b8 = 0;
  DAT_004109b4 = 0;
  DAT_004109b0 = &DAT_ffe0307e;
  DAT_004109ac = &LAB_ffe03078;
  DAT_004109a8 = 0;
  pcRam00410958 = (code *)0x1624;
  pcRam0041095c = (code *)0x1504;
  pcRam00410964 = (code *)0x1474;
  uRam00410988 = 0xffe0381c;
  iRam00410940 = 0;
  uRam0041098c = 0x1504;
  uRam00410990 = 0x1624;
  if (_DAT_ffe0307e == 1) {
    iRam0041097c = iRamffe03086;
    iRam00410980 = iRamffe0308a;
    iRam00410984 = iRamffe03092;
    uVar2 = uRamffe03096;
    iRam00410934 = iRamffe03082;
    uVar4 = uRamffe0309a;
    iVar7 = iRamffe0308e;
  }
  else {
    iRam0041097c = iRamffe03082;
    iRam00410980 = iRamffe03086;
    iRam00410984 = 0;
    iVar7 = 0;
    uVar4 = 0;
    uVar2 = 0;
    iRam00410934 = _DAT_ffe0307e;
  }
  if (uVar2 == uVar4) {
    iRam00410934 = -iRam00410934;
    iRam00410938 = -iRam0041097c;
    iRam0041093c = -iRam00410980;
  }
  else {
    iVar3 = uVar2 - iVar7;
    iRam00410934 = 0;
    iRam00410938 = 0;
    iRam0041093c = 0;
    if ((0xffe0381c < uVar2) || (uVar4 < 0xffe0381d)) {
      iRam00410940 = -iVar3;
    }
    if ((0x1504 < uVar2) || (uVar4 < 0x1505)) {
      pcRam0041095c = (code *)(iVar3 + 0x1504);
      pcRam00410964 = (code *)(iVar3 + 0x1474);
      pcRam004109a0 = pcRam0041095c;
      pcRam004109a4 = pcRam00410964;
    }
    if (((uVar2 < 0x1625) && (0x1624 < uVar4)) && (iVar7 != iRam00410984)) {
      pcRam00410958 = (code *)(0x1624 - iVar3);
    }
  }
  uRam00410930 = 0;
  piRam0041094c = (int *)(iRam00410940 + -0x1fc7e4);
  piRam00410968 = (int *)(iRam00410940 + -0x1fc7c0);
  uRam0041091c = unaff_D6;
  uRam00410920 = unaff_D7;
  uRam00410924 = unaff_A2;
  uRam00410928 = unaff_A3;
  uRam0041092c = unaff_A4;
  while (piRam0041094c != piRam00410968) {
    iRam00410910 = iRam0041093c + *piRam0041094c;
    iRam00410914 = piRam0041094c[1];
    iRam00410918 = piRam0041094c[2];
    piRam0041094c = piRam0041094c + 3;
    uRam0041090c = 0xffe0324c;
    (*pcRam0041095c)();
  }
  piRam00410944 = (int *)(iRam00410940 + -0x1fc7c0);
  iRam0041096c = iRam00410940 + -0x1fc7c0;
  piRam00410970 = (int *)(iRam00410940 + -0x1fc7a8);
  while (piRam00410944 != piRam00410970) {
    iRam00410910 = iRam00410934;
    if ((int)piRam00410944 < iRam0041096c) {
      iRam00410910 = iRam0041093c;
    }
    iRam00410910 = *piRam00410944 + iRam00410910;
    iRam00410914 = iRam00410934 + piRam00410944[1];
    iRam00410918 = piRam00410944[2];
    piRam00410944 = piRam00410944 + 3;
    uRam0041090c = 0xffe032d8;
    (*pcRam00410964)();
  }
  pcRam00410994 = (code *)0x1558;
  piRam00410948 = (int *)(iRam00410940 + -0x1fc7a8);
  iRam00410974 = iRam00410940 + -0x1fc70c;
  piRam00410978 = (int *)(iRam00410940 + -0x1fc6c4);
  while (piRam00410948 != piRam00410978) {
    iRam00410910 = iRam00410934;
    if ((int)piRam00410948 < iRam00410974) {
      iRam00410910 = iRam0041093c;
    }
    iRam00410910 = *piRam00410948 + iRam00410910;
    iRam00410914 = iRam00410934 + piRam00410948[1];
    iRam00410918 = piRam00410948[2];
    piRam00410948 = piRam00410948 + 3;
    uRam0041090c = 0xffe0336e;
    (*pcRam00410994)();
  }
  piVar8 = (int *)(iRam00410940 + -0x1fc6c4);
  piVar6 = (int *)(iRam00410940 + -0x1fc6c4);
  pbRam00410954 = (byte *)(iRam00410940 + -0x1fc6c4);
  while (piVar6 != piVar8) {
    pbVar9 = pbRam00410954 + 1;
    bVar1 = *pbRam00410954;
    uRam00410950 = (uint)(char)bVar1;
    piVar5 = piVar6 + 1;
    piRam00410960 = (int *)(*piVar6 + *(int *)(((int)(uRam00410950 & 0x30) >> 4) * 4 + 0x410930));
    iVar7 = *piRam00410960;
    piVar6 = piVar5;
    pbRam00410954 = pbVar9;
    if (((bVar1 & 0x80) == 0) || (iVar7 != 0)) {
      uRam00410998 = 0x410930;
      iVar3 = *(int *)((uRam00410950 & 3) * 4 + 0x410930);
      if (iVar3 != 0) {
        if ((bVar1 & 8) != 0) {
          iVar7 = iVar7 << 2;
        }
        iVar3 = iVar3 + iVar7;
        if ((bVar1 & 8) != 0) {
          iVar3 = iVar3 >> 2;
        }
        bRam0041099f = bVar1;
        *piRam00410960 = iVar3;
      }
    }
  }
  iRam00410918 = 0;
  iRam00410914 = 0;
  iRam00410910 = 0;
  uRam0041090c = 0xffe03464;
  (*pcRam00410958)();
  return;
}


/* ---- ffe03474 ---- */

undefined4 * FUN_ffe03474(undefined4 *param_1,undefined4 *param_2,uint param_3)

{
  undefined4 *puVar1;
  undefined4 *puVar2;
  undefined1 *puVar3;
  undefined4 *puVar4;
  
  puVar1 = param_1;
  if ((((ushort)param_2 | (ushort)param_1) & 3) == 0) {
    for (; 0xf < param_3; param_3 = param_3 - 0x10) {
      *puVar1 = *param_2;
      puVar1[1] = param_2[1];
      puVar2 = param_2 + 3;
      puVar4 = puVar1 + 3;
      puVar1[2] = param_2[2];
      param_2 = param_2 + 4;
      puVar1 = puVar1 + 4;
      *puVar4 = *puVar2;
    }
    for (; 3 < param_3; param_3 = param_3 - 4) {
      *puVar1 = *param_2;
      puVar1 = puVar1 + 1;
      param_2 = param_2 + 1;
    }
  }
  else {
    for (; 3 < param_3; param_3 = param_3 - 4) {
      *(undefined1 *)puVar1 = *(undefined1 *)param_2;
      *(undefined1 *)((int)puVar1 + 1) = *(undefined1 *)((int)param_2 + 1);
      puVar3 = (undefined1 *)((int)param_2 + 3);
      *(undefined1 *)((int)puVar1 + 2) = *(undefined1 *)((int)param_2 + 2);
      param_2 = param_2 + 1;
      *(undefined1 *)((int)puVar1 + 3) = *puVar3;
      puVar1 = puVar1 + 1;
    }
  }
  while (param_3 = param_3 - 1, -1 < (int)param_3) {
    *(undefined1 *)puVar1 = *(undefined1 *)param_2;
    puVar1 = (undefined4 *)((int)puVar1 + 1);
    param_2 = (undefined4 *)((int)param_2 + 1);
  }
  return param_1;
}


/* ---- ffe03504 ---- */

byte * FUN_ffe03504(byte *param_1,byte param_2,int param_3)

{
  ushort uVar1;
  int iVar2;
  int iVar3;
  byte *pbVar4;
  byte *pbVar5;
  bool bVar6;
  
  uVar1 = (ushort)param_2;
  if (0 < param_3) {
    bVar6 = param_3 == 8;
    pbVar4 = param_1;
    if (7 < param_3) {
      for (; ((uint)pbVar4 & 3) != 0; pbVar4 = pbVar4 + 1) {
        *pbVar4 = param_2;
        param_3 = param_3 + -1;
      }
      iVar3 = param_3 + -8;
      if (7 < param_3) {
        uVar1 = CONCAT11(param_2,param_2);
        iVar2 = iVar3;
        do {
          pbVar5 = pbVar4 + 4;
          *(uint *)pbVar4 = CONCAT22(uVar1,uVar1);
          pbVar4 = pbVar4 + 8;
          *(uint *)pbVar5 = CONCAT22(uVar1,uVar1);
          iVar3 = iVar2 + -8;
          bVar6 = 7 < iVar2;
          iVar2 = iVar3;
        } while (bVar6);
      }
      param_3 = iVar3 + 8;
      bVar6 = param_3 == 0;
    }
    while (!bVar6) {
      *pbVar4 = (byte)uVar1;
      param_3 = param_3 + -1;
      pbVar4 = pbVar4 + 1;
      bVar6 = param_3 == 0;
    }
  }
  return param_1;
}


/* ---- ffe03558 ---- */

void FUN_ffe03558(byte *param_1,byte *param_2,int param_3)

{
  byte *pbVar1;
  int iVar2;
  uint uVar3;
  int iVar4;
  uint uVar5;
  uint uVar6;
  byte *pbVar7;
  byte *pbVar8;
  
  pbVar1 = param_2 + param_3;
  uVar5 = 0xfee;
  uVar6 = 0;
  pbVar8 = param_1;
  while (param_2 != pbVar1) {
    uVar6 = uVar6 >> 1;
    pbVar7 = param_2;
    if ((uVar6 & 0x100) == 0) {
      pbVar7 = param_2 + 1;
      uVar6 = *param_2 | 0xff00;
    }
    if ((uVar6 & 1) == 0) {
      param_2 = pbVar7 + 2;
      uVar3 = (pbVar7[1] & 0xf0) << 4 | (uint)*pbVar7;
      iVar2 = (pbVar7[1] & 0xf) + 3;
      pbVar7 = pbVar8 + -(uVar5 - uVar3);
      if (uVar5 <= uVar3) {
        pbVar7 = pbVar7 + -0x1000;
      }
      for (iVar4 = 0;
          (((int)pbVar7 < (int)param_1 || ((int)pbVar8 <= (int)pbVar7)) && (iVar4 < iVar2));
          iVar4 = iVar4 + 1) {
        *pbVar8 = 0;
        pbVar7 = pbVar7 + 1;
        pbVar8 = pbVar8 + 1;
      }
      for (; iVar4 < iVar2; iVar4 = iVar4 + 1) {
        *pbVar8 = *pbVar7;
        pbVar7 = pbVar7 + 1;
        pbVar8 = pbVar8 + 1;
      }
      uVar5 = iVar2 + uVar5 & 0xfff;
    }
    else {
      param_2 = pbVar7 + 1;
      *pbVar8 = *pbVar7;
      uVar5 = uVar5 + 1 & 0xfff;
      pbVar8 = pbVar8 + 1;
    }
  }
  return;
}


/* ---- ffe03624 ---- */

/* WARNING: Globals starting with '_' overlap smaller symbols at the same address */

void FUN_ffe03624(int param_1,undefined1 **param_2,undefined1 **param_3)

{
  int iVar1;
  undefined4 uVar2;
  int *piVar3;
  undefined1 *puVar4;
  undefined1 *puVar5;
  int aiStack_48 [9];
  undefined1 *local_18;
  undefined4 local_14;
  undefined1 *local_10;
  undefined4 local_c;
  undefined1 local_6;
  undefined1 local_5;
  
  piVar3 = (int *)&stack0xffffffdc;
  aiStack_48[8] = 0xffe03640;
  FUN_00095720();
  if (PTR_FUN_ffe036fc != (undefined *)0x0) {
    aiStack_48[8] = 0xffe0364c;
    FUN_000957e8();
  }
  if (DAT_ffe03700 != 0) {
    aiStack_48[8] = 0xffe03658;
    FUN_00000000();
  }
  if (DAT_ffe03704 != 0) {
    aiStack_48[8] = 0xffe03664;
    FUN_00000000();
  }
  if (DAT_ffe03708 != 0) {
    piVar3 = aiStack_48 + 8;
    aiStack_48[8] = 0;
    FUN_00000000();
  }
  puVar4 = (undefined1 *)piVar3;
  if (DAT_ffe0370c != 0) {
    *(undefined4 *)((int)piVar3 + -4) = 0xffe0367e;
    iVar1 = FUN_00095800();
    puVar4 = (undefined1 *)((int)piVar3 + -4);
    *(int *)((int)piVar3 + -4) = iVar1 + 0xdc;
    *(undefined4 *)((int)piVar3 + -8) = 0xffe0368c;
    FUN_00000000();
  }
  if (DAT_ffe03710 != 0) {
    *(undefined4 *)(puVar4 + -4) = 0xffe03698;
    FUN_00000000();
  }
  if (param_1 == 0) {
    local_10 = &local_6;
    local_5 = 0;
    param_2 = &local_10;
    local_6 = 0;
    local_c = 0;
    local_18 = &local_5;
    param_3 = &local_18;
    local_14 = 0;
    param_1 = 1;
  }
  puVar5 = puVar4;
  _DAT_00304600 = param_3;
  if (DAT_ffe03714 != 0) {
    *(undefined1 ***)(puVar4 + -4) = param_3;
    *(undefined1 ***)(puVar4 + -8) = param_2;
    puVar5 = puVar4 + -0xc;
    *(int *)(puVar4 + -0xc) = param_1;
    *(undefined4 *)(puVar4 + -0x10) = 0xffe036d8;
    FUN_00000000();
  }
  *(undefined1 ***)(puVar5 + -4) = param_3;
  *(undefined1 ***)(puVar5 + -8) = param_2;
  *(int *)(puVar5 + -0xc) = param_1;
  *(undefined4 *)(puVar5 + -0x10) = 0xffe036e4;
  uVar2 = FUN_0000a720();
  *(undefined4 *)(puVar5 + -4) = uVar2;
  *(undefined4 *)(puVar5 + -8) = 0xffe036f0;
  FUN_0009566c();
  return;
}


/* ---- ffe03778 ---- */

void FUN_ffe03778(void)

{
  uint uVar1;
  uint uVar2;
  uint uVar3;
  uint in_D1;
  uint unaff_D3;
  uint uVar4;
  bool bVar5;
  bool bVar6;
  
  uVar2 = 0;
  uVar4 = 1;
  do {
    bVar6 = CARRY4(in_D1,in_D1);
    in_D1 = in_D1 * 2;
    uVar3 = uVar2 * 2 + (uint)bVar6;
    uVar1 = uVar3 - unaff_D3;
    uVar2 = uVar1;
    if (uVar3 < unaff_D3) {
      uVar2 = unaff_D3 + uVar1;
    }
    bVar5 = uVar3 < unaff_D3 && CARRY4(unaff_D3,uVar1);
    uVar1 = uVar4 * 2;
    bVar6 = CARRY4(uVar4,uVar4);
    uVar4 = uVar4 * 2 + (uint)bVar5;
  } while (!bVar6 && !CARRY4(uVar1,(uint)bVar5));
  return;
}


/* ---- ffe03792 ---- */

undefined8 FUN_ffe03792(void)

{
  uint in_D0;
  uint in_D1;
  
  return CONCAT44(((in_D0 >> 0x10) * (in_D1 & 0xffff) + (in_D0 & 0xffff) * (in_D1 >> 0x10)) *
                  0x10000 + (in_D0 & 0xffff) * (in_D1 & 0xffff),in_D1 << 0x10 | in_D1 >> 0x10);
}


/* ---- ffe037b2 ---- */

void FUN_ffe037b2(void)

{
  FUN_ffe03778();
  return;
}


/* ---- ffe037be ---- */

undefined4 FUN_ffe037be(void)

{
  undefined4 extraout_D1;
  
  FUN_ffe03778();
  return extraout_D1;
}


/* ---- ffe037cc ---- */

int FUN_ffe037cc(void)

{
  int iVar1;
  short extraout_A0w;
  
  iVar1 = FUN_ffe03778();
  if (extraout_A0w != 0) {
    iVar1 = -iVar1;
  }
  return iVar1;
}


/* ---- ffe037ee ---- */

int FUN_ffe037ee(void)

{
  int extraout_D1;
  int iVar1;
  int extraout_A0;
  
  FUN_ffe03778();
  iVar1 = extraout_D1;
  if (extraout_A0 != 0) {
    iVar1 = -extraout_D1;
  }
  return iVar1;
}


