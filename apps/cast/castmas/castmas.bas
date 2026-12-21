   10 rem *** happy merry ho ho!!! - jaime idolpx
   11 rem *** castmas: pick a player, pick movies, music, radio or pictures, merry christmas ***
   15 poke55,0:poke56,62:clr:rem basic stays below $3e00, where the sprites live
   16 rem the icon is off while the drive is in use: its sprites hang meatloaf
   20 poke53280,2:poke53281,0:poke646,1:printchr$(147);chr$(14);
   30 dv=peek(186):sp$="                                       "
   32 bu$="https://api.meatloaf.cc/media/":rem where the five lists live
   34 k$(1)="Movies":k$(2)="Music":k$(3)="Radio":k$(4)="Pictures":k$(5)="YouTube"
   36 f$(1)="movies":f$(2)="music":f$(3)="radio":f$(4)="images":f$(5)="youtube"
   40 dimn$(20),ty$(20),g$(8),m$(20),o(3),pt$(20):o(1)=28:o(2)=158:o(3)=5
   45 nf=12:dimfx(nf),fy(nf),fd(nf),pc(4):pc(1)=2:pc(2)=6:pc(3)=4:pc(4)=7
   47 gosub9500:rem the meatloaf icon sprites
   50 gosub5000:rem snow and a tree
   55 gosub9540:rem the icon, bottom right
   60 print"  Looking for players..."
   65 poke53269,0
   70 gosub1000:ifnd=0thenprint:print"  No players found. Bah, humbug!":end
   75 poke53269,63
   80 gosub2000:rem choose a player into n$
   90 gosub2700:rem choose a kind and load its list (back to the kinds while one is empty)
  110 gosub7000:rem choose an item into mi (it may also change player, kind or reload)
  120 printchr$(147);chr$(28);"* ";chr$(30);"* ";chr$(5);left$("Showing on "+n$,35)
  125 t$=pt$(pn):ifmi>0thent$=left$(m$(mi),38)
  126 ift$=""thent$="(what is already playing)":rem pt$() = title each player was sent
  130 printchr$(17);chr$(158);spc(int((40-len(t$))/2));t$;chr$(5)
  140 gosub8000:rem the snow scene between the lines on rows 4 and 17
  145 sx=100:sy=120:poke53269,0:rem the icon bounces in the sky while the snow falls (280)
  150 r=22:gosub8900:c$="P pause   R resume   S stop":gosub8950
  160 c$="F +30 s   B -30 s   + - volume":gosub8950
  170 c$="M media  C player  L reload  Q quit":printspc(int((40-len(c$))/2));c$;
  180 r=21:gosub8900:print"Starting the show...":fs=1
  185 ifmi>0thengosub6300:ifu$=""thenr=21:gosub8900:print"That one left the list: L to reload":mi=0
  190 open2,dv,2,"cast://"+n$:ifmi>0thenprint#2,"play "+u$:pt$(pn)=m$(mi)
  200 rem *** show the status, let it snow, act on a key ***
  210 poke53269,0:input#2,s$,p$,d$,t$
  220 r=19:gosub8900
  230 printleft$("State: "+s$+sp$,39)
  240 x$="--":ifp$<>""thenx=val(p$):gosub4000
  250 y$=x$:x$="":ifval(d$)>0thenx=val(d$):gosub4000:x$=" / "+x$
  260 printleft$("Time:  "+y$+x$+sp$,39)
  265 ifs$="error"thenprintleft$("Oops: "+t$+sp$,39):onfsgosub4500:fs=0:goto280:rem an error shows once
  270 iffsthenfs=0:printsp$:rem the first status clears "starting"
  280 poke53269,63:gosub8500:rem the snow falls a row
  290 getk$:ifk$=""then210
  300 poke53269,0:c$=""
  310 ifk$="p"thenc$="pause"
  320 ifk$="r"thenc$="resume"
  330 ifk$="s"thenc$="stop":pt$(pn)=""
  340 ifk$="f"thenc$="ff 30"
  350 ifk$="b"thenc$="rew 30"
  360 ifk$="+"thenc$="vol +5"
  370 ifk$="-"thenc$="vol -5"
  380 ifk$="m"thenclose2:k0=kd:gosub2500:on-(kd<>k0)gosub2710:gosub7000:goto120
  383 ifk$="c"thenclose2:gosub2000:gosub2700:gosub7000:goto120:rem the last player keeps playing
  386 ifk$="l"thenclose2:gosub7100:goto120
  390 ifk$="q"then500
  400 ifc$<>""thenprint#2,c$
  410 goto210
  500 poke53269,0:close2:close3:printchr$(147);chr$(28);"Merry ";chr$(30);"Christmas!";chr$(5)
  510 ifs$="playing"thenprint"Still playing on ";n$
  520 end
  999 :
 1000 rem *** read the cast:// listing into n$() and the player types into ty$(), count in nd ***
 1005 rem the listing is a basic program: 2 byte load address, then per
 1006 rem line 2 link bytes, 2 line number bytes, text, 0. link 0 = end.
 1010 nd=0:ln=0:k=-2:l$=""
 1020 open1,dv,0,"cast://"
 1030 get#1,g$(1),g$(2),g$(3),g$(4),g$(5),g$(6),g$(7),g$(8):s=st
 1040 forj=1to8:a$=g$(j):k=k+1
 1050 ifk>4thenifa$<>""thenl$=l$+a$:goto1090
 1060 ifk=1thenz=a$=""
 1070 ifk=2thenifzanda$=""then1100
 1080 ifk>4thengosub1200
 1090 nextj:ifs=0then1030
 1100 close1:return
 1200 rem *** end of a listing line: keep the name between the quotes and the type after them ***
 1210 k=0:ln=ln+1:ifln=1thenl$="":return:rem skip the header line
 1220 a=0:b=0:form=1tolen(l$):ifmid$(l$,m,1)<>chr$(34)then1250
 1230 ifa=0thena=m:goto1250
 1240 ifb=0thenb=m
 1250 nextm
 1260 ifb>a+1andnd<20thennd=nd+1:n$(nd)=mid$(l$,a+1,b-a-1):gosub1300
 1270 l$="":return
 1300 rem *** the type after the name, spaces dropped: son, rok, cca, atv, ftv, tiz ***
 1310 ty$(nd)="":form=b+1tolen(l$):a$=mid$(l$,m,1):ifa$<>" "thenty$(nd)=ty$(nd)+a$
 1320 nextm:return
 1999 :
 2000 rem *** choose a player from n$(), result in n$ ***
 2010 gosub9540:printchr$(147);chr$(28);"* ";chr$(30);"* ";chr$(5);"Which player?":print
 2020 fori=1tond:printchr$(158);right$(" "+mid$(str$(i),2),2);" ";chr$(154);ty$(i);" ";chr$(5);n$(i):nexti
 2030 print:input"Player";i:ifi<1ori>ndthen2030
 2040 n$=n$(i):pn=i:return
 2500 rem *** choose a kind for player pn into kd: a sonos plays music and radio only ***
 2510 gosub9540:printchr$(147);chr$(28);"* ";chr$(30);"* ";chr$(5);left$("What should "+n$+" play?",35):print
 2520 a=1:b=5:ifty$(pn)="son"thena=2:b=3
 2530 fori=atob:printchr$(158);right$(" "+mid$(str$(i-a+1),2),2);" ";chr$(5);k$(i):nexti
 2540 print:print"Number, C other player, Q quit"
 2550 a$="":input"Kind";a$:ifa$="c"thengosub2000:goto2510
 2555 ifa$="q"then500
 2560 i=val(a$):ifi<1ori>b-a+1then2550
 2570 kd=i+a-1:return
 2700 rem *** choose a kind, then load its list; an empty list goes back to the kinds ***
 2705 gosub2500
 2710 gosub9540:printchr$(147);"Unwrapping the ";k$(kd);" list ";:gosub6000:ifnm>0thenreturn
 2720 print:print:print"Nothing under the tree":print"("+e$+")":print:print"Q quit, any other key: back"
 2730 poke198,0
 2735 getk$:ifk$=""then2735
 2738 ifk$="q"then500
 2740 goto2705
 3999 :
 4000 rem *** seconds in x to m:ss in x$ ***
 4010 x$=mid$(str$(int(x/60)),2)+":"+right$(str$(100+x-int(x/60)*60),2):return
 4500 pt$(pn)="":return:rem the play failed: nothing we sent is playing (a refusal keeps the title)
 4999 :
 5000 rem *** title screen: snow, a greeting and a christmas tree ***
 5010 fori=1to70:p=int(rnd(1)*1000):poke1024+p,46+4*(rnd(1)<.3):poke55296+p,1:nexti
 5020 printchr$(19);chr$(17);spc(6);chr$(28);"Merry ";chr$(30);"Castmas";chr$(5);" from Meatloaf"
 5025 printspc(28);"& Jaime"
 5030 printchr$(17);spc(19);chr$(158);"*"
 5040 forr=1to7:printspc(20-r);chr$(18);
 5050 forj=1to2*r-1:c$=chr$(30):ifrnd(1)<.25thenc$=chr$(o(int(rnd(1)*3)+1))
 5060 printc$;" ";:nextj:printchr$(146):nextr
 5070 fori=1to2:printspc(18);chr$(149);chr$(18);"   ";chr$(146):nexti
 5080 printchr$(5):return
 5999 :
 6000 rem *** read the titles of list f$(kd) with meatloaf's json pointer queries ***
 6005 rem the file is an array of title/url objects. ask for /0/title, /1/title...
 6006 rem meatloaf parses the json and sends each value as petscii, and sends
 6007 rem nothing (st bit 2) for a pointer that matches nothing: the end.
 6008 rem channel 3 stays open, so a link is fetched only when its item plays.
 6010 poke53269,0:nm=0:e$="":close3
 6020 open3,dv,3,bu$+f$(kd)+".json"
 6030 print#3,"s":print#3,"status":gosub6200:e$=w$
 6040 ifleft$(e$,3)<>"200"thenclose3:return
 6050 print#3,"j /"+mid$(str$(nm),2)+"/title":gosub6200:ifw$=""thenreturn
 6055 ifleft$(w$,4)="json"thene$=w$:return:rem not a json list (an error page, say)
 6060 nm=nm+1:m$(nm)=w$:printchr$(o(int(rnd(1)*3)+1));"*";chr$(5);
 6080 ifnm<18then6050:rem 18 items fill the menu screen
 6100 return
 6200 rem *** one reply into w$: up to a cr or the end of the data ***
 6205 rem st bit 2 (read timeout) means no reply: then the one byte get# gives is junk.
 6210 w$=""
 6220 get#3,a$:s=st:if(sand2)thenw$="":return
 6225 ifa$=chr$(13)then6250
 6230 ifa$<>""andlen(w$)<250thenw$=w$+a$
 6240 ifs=0then6220
 6250 return
 6300 rem *** the link of item mi into u$ ("" if the list changed) ***
 6310 print#3,"j /"+mid$(str$(mi-1),2)+"/url":gosub6200:u$=w$:return
 6999 :
 7000 rem *** choose an item from m$(), result in mi. 0 = control what is playing.
 7005 rem c picks another player (and kind), l reloads the list ***
 7010 gosub9540:printchr$(147);chr$(28);"* ";chr$(30);"* ";chr$(5);left$(k$(kd)+" for "+n$,35):print
 7020 fori=1tonm:printchr$(158);right$(" "+mid$(str$(i),2),2);" ";chr$(5);left$(m$(i),35):nexti
 7025 printchr$(158);" 0 ";chr$(5);"keep what is playing"
 7030 print:print"Number, C other player, L reload list"
 7035 a$="":input"Which";a$:ifa$="c"thengosub2000:gosub2700:goto7010
 7040 ifa$="l"thengosub2710:goto7000:rem reload in this same frame, so l can be pressed any number of times
 7045 mi=val(a$):ifa$=""ormi<0ormi>nmthen7035
 7050 return
 7100 rem *** reload the list, then choose again ***
 7110 gosub2710:goto7000
 7999 :
 8000 rem *** the scene: candy-cane lines on rows 4 and 17, snowy ground on 16,
 8005 rem trees, presents, candy canes and snowmen standing on it, flakes above ***
 8010 fori=0to39:c=2+3*(iand1):poke1184+i,64:poke55456+i,c:poke1704+i,64:poke55976+i,c
 8020 poke1664+i,160:poke55936+i,1:nexti
 8030 fork=1to7:x=int(rnd(1)*36)+2:p=1624+x:c=p+54272:t=int(rnd(1)*4)
 8040 ift<>0then8060
 8050 pokep,160:pokec,9:fori=-41to-39:pokep+i,160:pokec+i,5:nexti:pokep-80,160:pokec-80,5:pokep-120,42:pokec-120,7:goto8090
 8060 ift=1thenpokep,219:pokec,pc(int(rnd(1)*4)+1):rem a present with a ribbon
 8070 ift=2thenpokep,74:pokec,2:rem a candy cane
 8080 ift=3thenpokep,79:pokec,1:pokep-40,15:pokec-40,1:rem a snowman
 8090 nextk
 8100 fork=1tonf:fx(k)=int(rnd(1)*40):fy(k)=5+int(rnd(1)*10):fd(k)=0:nextk:return
 8500 rem *** every flake falls a row and drifts (only drawn on empty sky); the icon moves ***
 8510 fork=1tonf:p=1024+40*fy(k)+fx(k):iffd(k)thenpokep,32
 8520 fy(k)=fy(k)+1:fx(k)=fx(k)+int(rnd(1)*3)-1:iffx(k)<0thenfx(k)=39
 8530 iffx(k)>39thenfx(k)=0
 8540 iffy(k)>15thenfy(k)=5:fx(k)=int(rnd(1)*40)
 8550 p=1024+40*fy(k)+fx(k):fd(k)=peek(p)=32:iffd(k)thenpokep,46+4*(rnd(1)<.3):pokep+54272,1
 8555 gosub8700
 8560 nextk:return
 8700 rem *** the meatloaf icon bounces around the sky (rows 5-15) ***
 8710 sx=sx+vx:ifsx<24orsx>320thenvx=-vx:sx=sx+2*vx
 8720 sy=sy+vy:ifsy<90orsy>157thenvy=-vy:sy=sy+2*vy
 8730 q=sxand255:fori=0to5:poke53248+i*2,q:poke53249+i*2,sy:nexti:poke53264,-(sx>255)*63:return
 8900 rem *** cursor to the start of row r ***
 8910 printchr$(19);:fori=1tor:printchr$(17);:nexti:return
 8950 rem *** c$ centred on its own row ***
 8960 printspc(int((40-len(c$))/2));c$:return
 8999 :
 9000 rem *** the meatloaf icon, from meatloaf-sprites.bas by idolpx: six single-colour
 9001 rem sprites drawn on top of each other, a white m and five coloured dots ***
 9010 data 0,0,0,0,0,0,128,0,16,192,0,48,224,0,112,240
 9020 data 0,240,248,1,240,252,3,240,254,7,240,255,15,240,255,159
 9030 data 240,255,159,240,255,159,240,255,159,240,255,159,240,255,159,240
 9040 data 255,159,240,255,159,240,255,159,240,255,159,240,255,159,240,1
 9060 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9070 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9080 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9090 data 0,0,0,0,0,0,0,0,7,0,0,7,0,0,7,2
 9110 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9120 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9130 data 0,0,0,0,0,0,0,0,0,0,0,0,7,0,0,7
 9140 data 0,0,7,0,0,0,0,0,0,0,0,0,0,0,0,10
 9160 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9170 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9180 data 7,0,0,7,0,0,7,0,0,0,0,0,0,0,0,0
 9190 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,7
 9210 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9220 data 0,0,0,0,7,0,0,7,0,0,7,0,0,0,0,0
 9230 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9240 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,5
 9260 data 0,0,0,0,0,0,0,0,7,0,0,7,0,0,7,0
 9270 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9280 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
 9290 data 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,3
 9500 rem *** load the icon to $3e00 (sprite blocks 248-253) and set its colours ***
 9510 fori=0to383:readq:poke15872+i,q:nexti
 9520 fori=0to5:poke2040+i,248+i:readq:poke53287+i,q:nexti
 9530 poke53276,0:poke53277,0:poke53271,0:vx=2:vy=1:return
 9540 rem *** park the icon in the bottom right corner and show it ***
 9550 sx=316:sy=225:gosub8730:poke53269,63:return
 9590 data 1,2,10,7,5,3:rem colours of the m and the dots
