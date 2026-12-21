10 rem *** castvideo: play a youtube video or a video link on a tv ***
20 poke53280,0:poke53281,0:poke646,1:printchr$(147);chr$(14);
30 dv=8:sp$="                                       "
40 np=2:dimp$(np):fori=1tonp:readp$(i):nexti
50 nv=2:dimv$(nv),w$(nv):fori=1tonv:readv$(i),w$(i):nexti
60 print"Cast video":print
70 fori=1tonp:printi;p$(i):nexti
80 print:input"Player";i:ifi<1ori>npthen80
90 n$=p$(i):print
100 fori=1tonv:printi;v$(i):nexti
110 printnv+1;"Type a link"
120 print:input"Video";i:ifi<1ori>nv+1then120
130 ifi<=nvthenl$=w$(i):goto160
140 print"Link (SHIFT for capitals):":gosub3000
150 ifl$=""then140
160 printchr$(147);"Player: ";n$:print
170 print"P pause  R resume  S stop  Q quit":print
180 print"Starting...":open2,dv,2,"cast://"+n$:print#2,"play "+l$
200 rem *** show the status until a key ***
210 input#2,s$,p$,d$,t$
220 printchr$(19);:fori=1to4:printchr$(17);:nexti
230 x$="":ifp$<>""thenx=val(p$):x$=" "+mid$(str$(int(x/60)),2)+":"+right$(str$(100+x-int(x/60)*60),2)
240 printleft$(s$+x$+sp$,39)
250 printleft$(t$+sp$,78)
255 ifs$="error"thenprint:printleft$("Last error: "+t$+sp$,78):rem an error shows only once
260 getk$:ifk$=""then210
270 ifk$="p"thenprint#2,"pause"
280 ifk$="r"thenprint#2,"resume"
290 ifk$="s"thenprint#2,"stop"
300 ifk$<>"q"then210
310 close2:printchr$(147);:end
900 rem *** players, by the name cast:// lists them under ***
910 data"roku ultra","james's fire tv (kitchen)"
920 rem *** videos: title, link (a youtube link or a direct video file) ***
930 data"Big Buck Bunny (YouTube)","https://www.youtube.com/watch?v=aqz-KE-bpKQ"
940 data"Big Buck Bunny (mp4 file)"
950 data"http://distribution.bbb3d.renderfarming.net/video/mp4/bbb_sunflower_1080p_30fps_normal.mp4"
2999 :
3000 rem *** line input (keeps : and , that input would drop) into l$ ***
3010 l$=""
3020 printchr$(18);" ";chr$(146);chr$(157);
3030 getk$:ifk$=""then3030
3040 ifk$=chr$(13)thenprint" ":return
3050 ifk$=chr$(20)andl$<>""thenl$=left$(l$,len(l$)-1):print" ";chr$(157);chr$(157);:goto3020
3060 ifk$<" "or(k$>chr$(127)andk$<chr$(160))then3030
3070 iflen(l$)<200thenl$=l$+k$:printk$;
3080 goto3020
