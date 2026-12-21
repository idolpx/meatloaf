10 rem *** castlist: list the media players meatloaf can cast to ***
20 poke53280,6:poke53281,0:poke646,3:printchr$(147);chr$(14);
30 print"Cast devices on the network":print
40 dv=8:print"Searching...":gosub1000:printchr$(145);"            ";chr$(145)
50 ifnd=0thenprint"None found":end
60 fori=1tond:printi;t$(i);" ";n$(i):nexti
70 print:print"Open one with:"
80 print"open 2,8,2,";chr$(34);"cast://";n$(1);chr$(34)
90 end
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
