10 rem *** castplay: send a link to a player and drive it with keys ***
20 poke53280,6:poke53281,6:poke646,1:printchr$(147);chr$(14);
30 print"Cast player":print
40 dv=8:print"Searching...":gosub1000:gosub2000
50 sp$="                                       "
60 print"Link (web address or local path):"
70 gosub3000:ifl$=""then60
80 open2,dv,2,"cast://"+n$:print#2,"play "+l$
90 printchr$(147);"Player: ";n$:print
100 print"P pause   R resume   S stop"
110 print"F +30 s   B -30 s    N next   V prev"
120 print"+ - volume   M mute   U unmute"
130 print"L new link   Q quit"
200 rem *** main loop: show the status, then act on a key ***
210 input#2,s$,p$,d$,t$
220 printchr$(19);:fori=1to8:printchr$(17);:nexti
230 printleft$("State: "+s$+sp$,39)
240 x$="--":ifp$<>""thenx=val(p$):gosub4000
250 y$=x$:x$="":ifd$<>""thenx=val(d$):gosub4000:x$=" / "+x$
260 printleft$("Time:  "+y$+x$+sp$,39)
270 printleft$("Media: "+t$+sp$,78)
280 getk$:ifk$=""then210
290 c$=""
300 ifk$="p"thenc$="pause"
310 ifk$="r"thenc$="resume"
320 ifk$="s"thenc$="stop"
330 ifk$="f"thenc$="ff 30"
340 ifk$="b"thenc$="rew 30"
350 ifk$="n"thenc$="next"
360 ifk$="v"thenc$="prev"
370 ifk$="+"thenc$="vol +5"
380 ifk$="-"thenc$="vol -5"
390 ifk$="m"thenc$="mute"
400 ifk$="u"thenc$="unmute"
410 ifk$="q"then500
420 ifk$="l"thenclose2:printchr$(147);"Player: ";n$:print:goto60
430 ifc$<>""thenprint#2,c$
440 goto210
500 close2:printchr$(147);
510 ifs$<>"idle"ands$<>"error"thenprint"Still ";s$;" on ";n$
520 end
999 :
1000 rem *** read the cast:// listing into n$(), count in nd ***
1005 rem the listing is a basic program: 2 byte load address, then per
1006 rem line 2 link bytes, 2 line number bytes, text, 0. link 0 = end.
1010 dimn$(20),t$(20),g$(8):nd=0:ln=0:k=-2:l$=""
1020 open1,dv,0,"cast://"
1030 get#1,g$(1),g$(2),g$(3),g$(4),g$(5),g$(6),g$(7),g$(8):s=st
1040 forj=1to8:a$=g$(j):k=k+1
1050 ifk>4thenifa$<>""thenl$=l$+a$:goto1090
1060 ifk=1thenz=a$=""
1070 ifk=2thenifzanda$=""then1100
1080 ifk>4thengosub1200
1090 nextj:ifs=0then1030
1100 close1:return
1200 rem *** end of a listing line: keep the name between the quotes ***
1210 k=0:ln=ln+1:ifln=1thenl$="":return:rem skip the header line
1220 a=0:b=0:form=1tolen(l$):ifmid$(l$,m,1)<>chr$(34)then1250
1230 ifa=0thena=m:goto1250
1240 ifb=0thenb=m
1250 nextm
1260 ifb>a+1andnd<20thennd=nd+1:n$(nd)=mid$(l$,a+1,b-a-1):gosub1300
1270 l$="":return
1300 rem *** the type column after the name: rok, son, cca, atv, ftv ***
1310 t$=mid$(l$,b+1)
1320 ifleft$(t$,1)=" "thent$=mid$(t$,2):goto1320
1330 t$(nd)=left$(t$+"   ",3):return
1999 :
2000 rem *** choose a device from n$(), result in n$ ***
2010 printchr$(145);"            ";chr$(145)
2020 ifnd=0thenprint"No cast devices found":end
2030 fori=1tond:printi;t$(i);" ";n$(i):nexti
2040 print:input"Device number";i:ifi<1ori>ndthen2040
2050 n$=n$(i):printchr$(147);"Player: ";n$:print:return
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
3999 :
4000 rem *** seconds in x to m:ss in x$ ***
4010 x$=mid$(str$(int(x/60)),2)+":"+right$(str$(100+x-int(x/60)*60),2):return
