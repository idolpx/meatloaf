10 rem *** chat: talk to an ai server through ai:// ***
20 dv=8:rem device number of meatloaf
30 p$="":rem provider name, empty = the default one
40 poke53280,11:poke53281,0:printchr$(147);chr$(14);chr$(153);
50 print"Chat with AI":print"/new starts over, q quits"
60 open15,dv,15:open2,dv,2,"ai://"+p$
70 input#15,e,e$:ife>0thenprint:print"?cannot open ai://";p$:printe;e$:goto900
99 :
100 rem *** ask ***
110 print:printchr$(5);"You> ";:gosub3000:printchr$(153);
120 ifl$="q"orl$="Q"then900
130 ifl$=""then110
140 print#2,l$
199 :
200 rem *** print the answer until st is not 0 ***
210 c=0:w$=""
220 get#2,a$:s=st
230 ifa$=" "ora$=chr$(13)thengosub1000:goto250
240 w$=w$+a$:iflen(w$)=40thengosub1100
250 ifs=0then220
260 gosub1100:ifc>0andc<40thenprint
270 ifs=64then110
280 print"?no answer from the drive, st =";s
290 input#15,e,e$:printe;e$
899 :
900 close2:close15:end
999 :
1000 rem *** word w$ is complete, a$ is the space or return after it ***
1001 rem c = characters on this line. at 40 the cursor is already on the next.
1010 gosub1100
1020 ifa$=" "andc<40thenprint" ";:c=c+1
1030 ifa$=" "thenreturn
1040 ifc<40thenprint
1050 c=0:return
1099 :
1100 rem *** print w$, on a new line if it does not fit ***
1110 ifw$=""thenreturn
1120 ifc=40thenc=0
1130 ifc+len(w$)>40thenprint:c=0
1140 printw$;:c=c+len(w$):w$="":return
2999 :
3000 rem *** line input (keeps : and , that input would drop) into l$ ***
3010 l$=""
3020 printchr$(18);" ";chr$(146);chr$(157);
3030 getk$:ifk$=""then3030
3040 ifk$=chr$(13)thenprint" ":return
3050 ifk$=chr$(20)andl$<>""then3100
3060 ifk$=chr$(160)thenk$=" ":rem shift+space
3070 ifk$<" "or(k$>chr$(127)andk$<chr$(160))then3030
3080 iflen(l$)<200thenl$=l$+k$:printk$;:poke212,0:rem no quote mode
3090 goto3020
3100 l$=left$(l$,len(l$)-1):print" ";chr$(157);chr$(157);:goto3020
