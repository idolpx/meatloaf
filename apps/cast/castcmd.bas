10 rem *** castcmd: type cast commands, see each player status line ***
20 poke53280,11:poke53281,0:poke646,13:printchr$(147);chr$(14);
30 print"Cast command console":print
40 dv=8:print"Searching...":gosub1000:gosub2000
50 open2,dv,2,"cast://"+n$:gosub4000
100 print">";:gosub3000:ifl$="q"thenclose2:end
102 ifl$="?"thengosub4000:goto100
104 ifl$="p"thenclose2:gosub2000:goto50
110 ifl$<>""thenprint#2,l$
120 input#2,s$,p$,d$,t$
130 prints$;" ";p$;:ifd$<>""thenprint"/";d$;
135 print" ";t$:print
140 goto100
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
4000 rem *** command list ***
4010 print"Commands: play <link>, pause, resume,"
4020 print"stop, seek <s>, ff, rew, next, prev,"
4030 print"vol <0-100>, vol +5, mute, unmute,"
4040 print"clip <link> (vol), sonos only."
4050 print"Empty line = status, ? = this list,"
4060 print"p = other player, q = quit.":print:return
