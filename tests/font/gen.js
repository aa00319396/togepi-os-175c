const conv=require('lv_font_conv/lib/cli.js');const fs=require('fs');
conv.run(['--font','tc.otf','--size','19','--bpp','4','--no-compress','--no-prefilter','--no-kerning','--format','lvgl','--lv-include','lvgl.h','-r','0x20-0x7E','--symbols',fs.readFileSync('chars.txt','utf8'),'-o','togepi_font_tc_16.c']).then(()=>console.log('ok')).catch(e=>{console.error(e);process.exit(1)});
