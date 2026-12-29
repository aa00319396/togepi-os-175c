import re,sys,subprocess
from fontTools.ttLib import TTCollection
R=sys.argv[1]
c=TTCollection('/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc')
for f in c.fonts:
    if f['name'].getDebugName(1)=='Noto Sans CJK TC': f.save('tc.otf'); cm=f.getBestCmap(); break
old={chr(int(x,16)) for x in re.findall(r'/\* U\+([0-9A-F]+)',subprocess.run(['git','-C',R,'show','HEAD:main/togepi_font_tc_16.c'],capture_output=True,text=True).stdout)}
ch=set(old)
for hi in range(0xA4,0xC7):
    for lo in list(range(0x40,0x7F))+list(range(0xA1,0xFF)):
        try: ch.add(bytes([hi,lo]).decode('big5'))
        except: pass
ch|={chr(x) for x in range(0x3041,0x3097)}|{chr(x) for x in range(0x30A1,0x30FD)}
ch|=set('，。！？、；：「」『』（）《》〈〉【】…—～・｜％＋－＝／＆＠＃＊０１２３４５６７８９°℃×÷±→←↑↓↗↘●○◆◇■□▲△▼▽★☆♪♥♡✓“”‘’–·•¥€')
ch|=set('喵啾咪哇欸唷囉吧啦嗨喲噗嗚呦哩恰欸嘿咦噢糟餒嗯哼嘟噹裡麼峰群著喔台灣綫沒為')
ch={c for c in ch if ord(c)>0x7e and ord(c) in cm}
print('glyphs',len(ch)+95,'missing old',old-ch-{chr(i) for i in range(0x20,0x7f)})
open('chars.txt','w').write(''.join(sorted(ch)))
