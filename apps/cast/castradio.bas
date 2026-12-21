10 rem *** castradio: internet radio presets on any cast player ***
20 poke53280,2:poke53281,0:poke646,7:printchr$(147);chr$(14);
30 print"Cast radio":print
40 dv=8:print"Searching...":gosub1000:gosub2000
50 ns=3:dims$(ns),u$(ns):fori=1tons:reads$(i),u$(i):nexti
60 sp$="                                       "
70 fori=1tons:printi;s$(i):nexti
80 print:print"1-";mid$(str$(ns),2);" station  + - volume"
90 print"S stop    Q quit"
100 open2,dv,2,"cast://"+n$
200 rem *** main loop: show the status, then act on a key ***
210 input#2,a$,p$,d$,t$
220 printchr$(19);:fori=1to12:printchr$(17);:nexti
230 x$="":ifp$<>""thenx=val(p$):x$=" "+mid$(str$(int(x/60)),2)+":"+right$(str$(100+x-int(x/60)*60),2)
240 printleft$(a$+x$+sp$,39)
250 x$="":fori=1tons:ift$=u$(i)thenx$=s$(i)
260 nexti:printleft$(x$+sp$,39)
270 getk$:ifk$=""then210
280 k=val(k$):ifk>=1andk<=nsthenprint#2,"play "+u$(k):goto210
290 ifk$="+"thenprint#2,"vol +5"
300 ifk$="-"thenprint#2,"vol -5"
310 ifk$="s"thenprint#2,"stop"
320 ifk$="q"then400
330 goto210
400 close2:printchr$(147);
410 ifa$<>"idle"anda$<>"error"thenprint"Still ";a$;" on ";n$
420 end
900 rem *** stations: name, stream address ***
910 data"SLAY Radio (C64 remixes)","http://relay3.slayradio.org:8000/"
920 data"Radio Paradise","http://stream.radioparadise.com/mp3-128"
930 data"FIP (Radio France)","http://icecast.radiofrance.fr/fip-midfi.mp3"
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
