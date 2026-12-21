100 goto9000:rem init is at the end

200 print"{clr}{red}*{grn}*{wht}Showing on player{grn}*{red}*{wht}{down}":printleft$(n$(pn),21):t$="":ifmithent$=m$(mi):rem now showing
210 print"{yel}"spc((22-len(t$))/2)t$:poke214,16:print
220 print"  {yel}P{wht} pause  {yel}R{wht} resume":print"  {yel}S{wht} stop   {yel}+-{wht}volume":rem keys
225 print"  {yel}F{wht} +30 s  {yel}B{wht} -30 s"
230 print"  {yel}M{wht} media  {yel}C{wht} player":print"  {yel}L{wht} reload {yel}Q{wht} quit";
240 gosub8500:rem no return above: it would scroll
260 ifmithengosub8400:print#2,"play "u$v$:rem one print#, no copy

300 gosub8600:x$="--":ifp$<>""thenx=val(p$):gosub1000:rem the status loop
310 y$=x$:x$="        ":ifval(d$)>0thenx=val(d$):gosub1000:x$=" / "+x$
315 ifs$=""thens$="no reply":rem a failed open or a timeout leaves it empty
320 poke214,13:print:print"State: {yel}"s$"    {wht}":print"Time:  {yel}"y$x$"     {wht}";
360 getk$:ifk$=""then300

400 c$="":ifk$="p"thenc$="pause":rem the keys
410 ifk$="r"thenc$="resume"
420 ifk$="s"thenc$="stop"
430 ifk$="f"thenc$="ff 30"
440 ifk$="b"thenc$="rew 30"
450 ifk$="+"thenc$="vol +5"
460 ifk$="-"thenc$="vol -5"
470 ifk$="m"thenclose2:k0=kd:gosub2100:on-(kd<>k0)gosub2210:gosub2300:goto200
480 ifk$="c"thenclose2:gosub2000:gosub2200:gosub2300:goto200:rem the last one keeps playing
490 ifk$="l"thenclose2:gosub2210:gosub2300:goto200:rem reload the list
500 ifk$="q"then530
510 ifc$<>""thengosub8800
520 goto300
530 close2:close3:poke36879,27:print"{blu}{clr}{swuc}"e$:end:rem quit: power-on look, message e$

1000 m=int(x/60):x$=mid$(str$(m),2)+":"+right$(str$(100+x-60*m),2):return:rem secs x to m:ss

2000 print"{clr}Which player?":print:fori=1tond:print"{yel}"i"{cyn}"y$(i)" {wht}"n$(i):next:rem choose pn
2030 print:a$="":input"Player";a$:i=val(a$):ifi<1ori>ndthen2030
2040 pn=i:return

2100 print"{clr}What should":print"{wht}"n$(pn)" play?":print:rem choose kind kd
2120 fori=1to5:print"{yel}"i"{wht}"k$(i):next:print:print"{yel}#{wht}, {yel}Q{wht} quit"
2140 a$="":input"Kind";a$:ifa$="q"then530
2160 i=val(a$):ifi<1ori>5then2140
2170 kd=i:return

2200 gosub2100:rem choose a kind, then load its list; falls into 2210
2210 print"{clr}Loading "k$(kd):gosub8300:ifnmthenreturn:rem load the list of kind kd
2220 goto2200:rem empty: back to the kinds

2300 print"{clr}"k$(kd)" for":printleft$(n$(pn),21):print:fori=1tonm:print"{yel}"i;:rem item mi
2310 print"{wht}"m$(i):next:print"{yel} 0 {wht}keep playing"
2330 a$="":input"Which";a$:mi=val(a$):ifa$=""ormi<0ormi>nmthen2330
2360 return

8100 nd=0:open1,dv,0,"cast://":get#1,a$,a$:ln=0:rem read the cast:// listing
8110 get#1,a$,b$:ifb$=""orstthen8190:rem a link's high byte is 0 only at the end
8120 get#1,a$,a$:l$="":forj=0to0:get#1,a$:ifa$<>""thenl$=l$+a$:j=-1
8140 next:ln=ln+1:ifln=1then8110:rem skip the header line
8150 a=0:b=0:fori=1tolen(l$):ifmid$(l$,i,1)=q$thenb=a:a=i
8170 next:ifb=0ornd=8then8110
8180 nd=nd+1:n$(nd)=mid$(l$,b+1,a-b-1):y$(nd)="":rem then the type: rok, son, cca, atv, ftv
8185 fori=a+1tolen(l$):a$=mid$(l$,i,1):ifa$<>" "theny$(nd)=y$(nd)+a$
8188 next:goto8110
8190 close1:return

8300 nm=0:close3:open3,dv,3,bu$+f$(kd)+".json":wl=40:rem the json list on channel 3
8310 print#3,"s":print#3,"status":gosub8700:ifleft$(w$,3)<>"200"thenclose3:return
8320 print#3,"j /"+mid$(str$(nm),2)+"/title":gosub8700:ifw$=""thenreturn
8330 ifleft$(w$,4)="json"thenreturn:rem not a json list (an error page, say)
8340 nm=nm+1:m$(nm)=left$(w$,17):print"*";:ifnm<16then8320
8350 return

8400 u$="":v$="":wl=64:print#3,"j /"+mid$(str$(mi-1),2)+"/url":gosub8700:u$=w$:rem link of mi
8410 ifa$<>chr$(13)ands=0thengosub8700:v$=w$:rem in two pieces, up to 128
8420 return

8500 close2:open2,dv,2,"cast://"+n$(pn):return:rem talk to player pn on channel 2

8600 s$="":p$="":d$="":input#2,s$,p$,d$:return:rem the status, cleared: a timeout keeps old; 4th field dropped

8700 w$="":rem one reply on channel 3 into w$: up to a cr, at most wl characters (the rest stays)
8710 get#3,a$:s=st:if(sand2)thenw$="":return:rem a timeout: no reply
8720 ifa$=chr$(13)thenreturn
8730 ifa$<>""thenw$=w$+a$
8740 ifs=0andlen(w$)<wlthen8710
8750 return

8800 print#2,c$:return:rem send command c$ to the player

9000 poke36879,10:print"{clr}{wht}{swlc}";:poke198,0:dv=peek(186):ifdv<8thendv=8
9030 dimn$(8),y$(8),m$(16),k$(5),f$(5):q$=chr$(34):e$="bye!":rem red border, black screen
9040 k$(1)="Movies":k$(2)="Music":k$(3)="Radio":k$(4)="Pictures":k$(5)="YouTube"
9050 f$(1)="movies":f$(2)="music":f$(3)="radio":f$(4)="images":f$(5)="youtube"
9060 bu$="https://api.meatloaf.cc/media/":print"Finding players...":gosub8100
9080 ifnd=0thene$="no players found.":goto530
9120 gosub2000:gosub2200:gosub2300:goto200
