#import "../../vorlage.typ": *

// One section per chapter; they stay out of the table of contents.
#show heading.where(level: 2): set heading(outlined: false)

// A question in bold, kept on the page together with the start of its answer.
#let fa(nr, frage, antwort) = {
  block(above: 1.3em, below: 0.55em, sticky: true,
    text(weight: "bold")[#numbering("1.", nr) #frage])
  antwort
}

= Antworten auf die Verständnisfragen <kap-antworten>

Dieses Kapitel beantwortet die Fragen am Ende der Kapitel 1 bis 15. Wer mit ihnen lernen will, versucht es zuerst selbst, ohne nachzusehen.

== Zu Kapitel 1: Überblick <antworten-1>

#fa(1)[Warum genügt es nicht, alle Empfänger gleichzeitig zu starten?][
Weil ihre Soundkarten verschieden schnell laufen. Bei 50 ppm Unterschied sind sie nach einer Minute 3 ms und nach einer Stunde 180 ms auseinander.
]
#fa(2)[Was bedeutet der Zeitstempel in einem Paket, und auf welche Uhr bezieht er sich?][
Er sagt, wann der erste Frame den Lautsprecher verlassen soll. Er bezieht sich auf die Uhr des Senders, die Masterzeit.
]
#fa(3)[Welche drei Uhren gleicht Vergil an?][
Die Soundkarte des Senders, die Systemuhren der Rechner und die Soundkarte jedes Empfängers.
]
#fa(4)[Wozu braucht ein Empfänger die Ausgabelatenz, wenn er doch die Uhr des Senders kennt?][
Die Uhr sagt ihm, wann ein Frame zu *hören* sein soll. Er bestimmt aber nur, wann er ihn dem Treiber *übergibt*. Dazwischen liegt die Ausgabelatenz, um die er früher dran sein muss.
]

== Zu Kapitel 2: Grundlagen <antworten-2>

#fa(1)[Wie weit laufen zwei Soundkarten mit 20 ppm Unterschied in einer Stunde auseinander?][
3600 s × 20 · 10#super[−6] = 72 ms.
]
#fa(2)[Warum darf ein Audio-Callback keinen Speicher anfordern?][
Die Speicherverwaltung kann intern einen Lock nehmen oder das Betriebssystem fragen. Beides dauert unbestimmt lange, und der Callback hat nur wenige Millisekunden.
]
#fa(3)[Was lernt der integrale Anteil eines PI-Reglers?][
Die dauernde Störung, gegen die er anhalten muss, bei Vergil den Geschwindigkeitsunterschied zweier Uhren. Er hält sie auch dann, wenn der Fehler null ist.
]
#fa(4)[Warum ist eine Wiederholung verlorener Pakete, wie TCP sie macht, hier keine gute Idee?][
Ein wiederholtes Paket kommt oft zu spät, und alles dahinter muss warten. Außerdem müssten bei Multicast viele Empfänger einzeln nachfordern.
]
#fa(5)[Warum beginnen alle Regler mit hoher Bandbreite?][
Am Anfang ist der Fehler groß, und ein schneller Regler baut ihn rasch ab. Danach zählt Ruhe mehr als Tempo, und eine kleine Bandbreite lässt weniger Rauschen durch.
]

== Zu Kapitel 3: Architektur <antworten-3>

#fa(1)[Warum verschickt der Audio-Callback des Senders die Pakete nicht selbst?][
Senden ist ein Aufruf ins Betriebssystem und kann blockieren. Der Callback legt das Paket nur ab, ein eigener Thread verschickt es.
]
#fa(2)[Was unterscheidet `endPhase()` von einem Signal?][
`endPhase()` beendet nur die laufende Phase, `run()` liefert `true`, und das Programm geht zur nächsten über. Nach einem Signal liefert `run()` `false`, auch bei allen folgenden Aufrufen.
]
#fa(3)[Warum steht `player_` in `PlaybackSession` hinter `ring_` und `playback_`?][
Mitglieder werden in umgekehrter Reihenfolge zerstört. So verschwindet zuerst das Gerät, dessen Callback Ring und Wiedergabe benutzt, und erst danach das, worauf er zugreift.
]
#fa(4)[Warum wird die Soundkarte erst nach dem ersten Paket geöffnet?][
Erst dann sind Abtastrate und Kanalzahl bekannt. Außerdem steht dann fest, dass wirklich Pakete ankommen.
]

== Zu Kapitel 4: Die Protokolle <antworten-4>

#fa(1)[Woran erkennt ein Empfänger, dass der Sender neu gestartet wurde?][
An der `session`. Sie ist je Lauf eine neue Zufallszahl.
]
#fa(2)[Warum steht das Format in jedem Paket und nicht nur in der Meldung des Senders?][
Der Empfänger kann an jeder Stelle einsteigen, braucht den Steuerkanal nicht und kann nie ein veraltetes Format benutzen.
]
#fa(3)[Welche Pakete gehören zu einem Paritätspaket mit `seq` = 40, `group` = 3 und `stride` = 5?][
40, 45 und 50.
]
#fa(4)[Warum gehen die Antworten des Masters an die ganze Gruppe?][
So braucht der Master keine Adressen zu verwalten, und alle Knoten benutzen einen Socket und eine Gruppe. Für wen eine Antwort ist, sagt `targetId`.
]
#fa(5)[Warum darf ein Name keine Steuerzeichen enthalten?][
Namen erscheinen auf fremden Terminals. Mit einer Escape-Sequenz könnte jemand dort die Anzeige verändern.
]

== Zu Kapitel 5: Uhrenabgleich <antworten-5>

#fa(1)[Der Hinweg eines Pakets dauert 300 µs, der Rückweg 200 µs, die Uhren gehen gleich. Welchen Offset misst der Slave?][
$(300 - 200) / 2 = 50$ µs, obwohl der wahre Offset null ist. Das ist der Fehler durch ungleiche Laufzeiten.
]
#fa(2)[Warum beginnt der Servo mit der Messung der kürzesten Laufzeit und nicht mit dem Mittelwert?][
Störungen verlängern die Laufzeit immer, sie verkürzen sie nie. Die kürzeste Messung ist die am wenigsten gestörte; ein Mittelwert enthielte alle Störungen.
]
#fa(3)[Warum verwirft der Servo Messungen mit langer Laufzeit nicht einfach?][
Auch eine langsame Messung kann zeigen, dass die Gerade falsch ist: wenn sie weiter danebenliegt, als ihre Laufzeit erklärt. Außerdem steckt in $a$ und $b$ auch der Offset. Ändert eine Uhr ihre Geschwindigkeit, sieht das für eine Grenze je Richtung wie ein längerer Weg aus, und gute Messungen fielen weg.
]
#fa(4)[Was bedeutet `Holdover`, und warum spielt der Empfänger dabei weiter?][
Seit über zwei Sekunden kam keine Messung. Die letzte Abbildung gilt weiter, weil Quarze ihre Geschwindigkeit nur langsam ändern.
]
#fa(5)[Warum werden Kernel-Zeitstempel nicht einfach geglaubt?][
Sie stammen oft von einer anderen Uhr mit anderem Nullpunkt, manchmal auch anderer Geschwindigkeit. Abstand und Tempo müssen erst gemessen werden.
]
#fa(6)[Eine Messung liegt 3 ms neben der Vorhersage. Ihre Laufzeit war 4 ms länger als die kürzeste im Fenster. Was macht der Servo damit?][
Er lässt die Gerade, wie sie ist. Die längere Laufzeit kann bis zu 4 ms Abweichung erklären. Die 3 ms sagen also nichts über die Uhren.
]

== Zu Kapitel 6: Der Sender <antworten-6>

#fa(1)[Warum liest der Callback die Uhr, noch bevor er prüft, ob Platz im Ring ist?][
Das Zeitfilter muss jeden Callback sehen. Überspränge es die verworfenen, liefe die Zeitachse falsch weiter.
]
#fa(2)[Was wäre die Folge, wenn der Sender die rohen Callback-Zeiten als Stempel verschickte?][
Alle Empfänger regelten auf ein zitterndes Ziel. Ihre Resampler änderten ständig das Tempo.
]
#fa(3)[Warum misst `lost()` Zeit und nicht Callbacks?][
Nach einer Blockade kommen alle aufgestauten Callbacks auf einmal. Gezählt sähe das aus wie ein langer Ausfall, obwohl kaum Zeit vergeht.
]
#fa(4)[Welche Verluste kann `--fec 4 --fecStride 2` nicht reparieren?][
Zwei oder mehr Verluste in derselben Gruppe, also zum Beispiel drei Pakete in Folge oder die Pakete 0 und 4.
]
#fa(5)[Warum darf die Reparatur nicht länger dauern als die Latenz?][
Das reparierte Paket käme nach seinem Termin und wäre wertlos.
]
#fa(6)[Warum zählt ein verspäteter Callback höchstens 0,5 ms, ein zu früher aber ganz?][
Ein beschäftigter Rechner kann einen Callback aufhalten, aber nicht vorziehen. „Zu spät“ sagt deshalb wenig über die Soundkarte. „Zu früh“ heißt immer, dass die Linie zu spät liegt.
]

== Zu Kapitel 7: Empfang <antworten-7>

#fa(1)[Was geschähe, wenn ein verlorenes Paket einfach ausgelassen würde?][
Alle folgenden Frames rückten im Ring um ein Paket vor und kämen 5 ms zu früh. Die Zuordnung zwischen Position und Zeitpunkt stimmte nicht mehr.
]
#fa(2)[Warum müssen Anzahl _und_ Zeit überschritten sein, bevor ein Paket als verloren gilt?][
Pakete kommen in Schüben. Die Anzahl allein ist dann in einem Augenblick erreicht. Die Zeit allein sagt nichts, solange kaum etwas nachkommt.
]
#fa(3)[Woran erkennt der Assembler, ob ein verspätetes Paket ein Duplikat ist?][
Er merkt sich die letzten 64 Pakete. Steht es dort als ausgeliefert, ist es eine Kopie, sonst kam es zu spät.
]
#fa(4)[Wie kommt ein repariertes Paket zu seinem Zeitstempel?][
Das Paritätspaket enthält auch das XOR der Zeitstempel. Verknüpft mit denen der übrigen Pakete ergibt es den fehlenden.
]
#fa(5)[Was tut ein Empfänger, wenn ein zweiter Sender dieselbe Gruppe benutzt?][
Er bleibt beim ersten und zählt die anderen als `foreign packets`. Erst wenn der erste 200 ms lang schweigt, wechselt er.
]

== Zu Kapitel 8: Wiedergabe <antworten-8>

#fa(1)[Der Fehler ist +12 Frames. Muss der Empfänger schneller oder langsamer lesen?][
Schneller. Der fällige Frame liegt vor dem nächsten, der Empfänger ist also zu spät dran.
]
#fa(2)[Warum wird zwischen zwei Punkten der Zeitachse interpoliert, statt von den neuesten aus zurückzurechnen?][
Die neuesten Punkte liegen rund 100 ms in der Zukunft. Ein kleiner Fehler in ihrem 5-ms-Abstand würde beim Zurückrechnen zwanzigfach verstärkt.
]
#fa(3)[Was hat der integrale Anteil gelernt, wenn der Kreis eingeschwungen ist?][
Den Geschwindigkeitsunterschied zwischen der Soundkarte des Senders und der eigenen.
]
#fa(4)[Warum richtet sich der Empfänger bei 8 ms Fehler neu aus, statt zu regeln?][
Mit höchstens 0,5 % Korrektur bräuchte er dafür 1,6 Sekunden, in denen er hörbar neben den anderen läge. Ein kurzer Aussetzer ist besser.
]
#fa(5)[Wie spielt eine 48-kHz-Karte einen Strom mit 44,1 kHz?][
Der Resampler liest je Ausgangsframe im Mittel 0,91875 Eingangsframes. Die Feinregelung ändert dieses Verhältnis nur minimal.
]

== Zu Kapitel 9: Nebenläufigkeit <antworten-9>

#fa(1)[Warum genügt dem Schreiber für seinen eigenen Zähler `memory_order_relaxed`?][
Nur er ändert ihn. Er liest also immer seinen eigenen letzten Wert, eine Abstimmung mit anderen ist nicht nötig.
]
#fa(2)[Warum passt für die Uhrenabbildung kein Ring?][
Ein Ring liefert alle Werte der Reihe nach an *einen* Leser. Hier zählt nur der neueste, und mehrere Threads lesen ihn.
]
#fa(3)[Was tut der Audiothread, wenn der Seqlock viermal scheitert?][
Er benutzt die vorige Abbildung weiter. Sie ist höchstens einen Bruchteil einer Sekunde alt.
]
#fa(4)[Warum wird der Empfang auf seinem eigenen Thread beendet?][
Der Socket gehört diesem Thread. Ein Socket darf nicht von einem Thread geschlossen werden, während ein anderer ihn benutzt.
]
#fa(5)[Was würde passieren, wenn beide Zähler eines Rings in derselben Cache-Zeile lägen?][
Das Ergebnis bliebe richtig, aber die Prozessorkerne nähmen sich die Zeile bei jeder Änderung gegenseitig weg. Das kostet Zeit.
]

== Zu Kapitel 10: Steuerung <antworten-10>

#fa(1)[Woher weiß ein Empfänger mit zwei Netzwerkkarten, auf welcher er dem Audiostrom beitreten muss?][
Er hat je Schnittstelle einen Socket für den Steuerkanal. Auf dem, der die Meldung des Senders empfing, tritt er bei.
]
#fa(2)[Warum braucht `SetLevel` keine eigene Bestätigung?][
Der Empfänger meldet seinen Zustand ohnehin, nach einem Befehl sofort. Zeigt die Meldung den gewünschten Wert, kam der Befehl an.
]
#fa(3)[Warum heißt der Befehl „setze auf 40“ und nicht „10 leiser“?][
Er wird bei Bedarf wiederholt und kann doppelt ankommen. „Setze auf 40“ schadet dann nicht.
]
#fa(4)[Was kann ein Fremder im selben Netz anrichten, was nicht?][
Er kann mithören, Lautstärken ändern und einen falschen Sender betreiben. Das Protokoll bietet ihm keinen Weg, Dateien zu lesen, Programme zu starten oder Einstellungen dauerhaft zu ändern.
]

== Zu Kapitel 11: Kalibrierung <antworten-11>

#fa(1)[Warum kann Vergil die Ausgabelatenz nicht selbst berechnen?][
Sie entsteht hinter dem Callback, in Treiber, Wandler und Verstärker. Davon sieht das Programm nichts.
]
#fa(2)[Warum ist der Testton ein Rauschimpuls und kein Piepton?][
Ein Piepton sieht nach jeder Schwingung wieder gleich aus, die Korrelation hätte viele fast gleich hohe Spitzen. Rauschen passt nur an einer einzigen Stelle.
]
#fa(3)[Die Latenz des Mikrofons ist unbekannt. Wann stört das, wann nicht?][
Nicht, wenn alle Räume mit demselben Mikrofon gemessen werden: Der Fehler ist überall gleich. Es stört, wenn man absolute Werte braucht oder verschiedene Mikrofone benutzt.
]
#fa(4)[Warum folgt das Kalibrierprogramm der Uhr des Senders?][
Die Pakete sagen in Masterzeit, wann ein Impuls fällig ist. Die Aufnahme hat lokale Zeiten. Nur mit der Abbildung lassen sich beide vergleichen.
]

== Zu Kapitel 12: Betrieb <antworten-12>

#fa(1)[Warum wartet das Programm beim Start nicht selbst auf eine fehlende Soundkarte?][
Das übernimmt systemd mit `Restart=always`. Das Programm bleibt einfacher, und der Fehler steht im Journal.
]
#fa(2)[Warum bricht es bei einer unbekannten Einstellung ab?][
Ein Tippfehler bliebe sonst unbemerkt, und das Programm liefe mit der Voreinstellung.
]
#fa(3)[`loop` zeigt +38 ppm und `drift` auch. Ist das gut oder schlecht?][
Gut. Die Korrektur entspricht genau dem Unterschied der Soundkarten, der Regelkreis ist eingeschwungen.
]
#fa(4)[`lead` schwankt zwischen 2 und 99 ms. Was bedeutet das, und was hilft?][
Manche Pakete kommen erst 2 ms vor ihrem Termin an, das Netz stockt also zeitweise fast 100 ms. Es hilft ein besseres Netz oder eine höhere Latenz am Sender.
]
#fa(5)[Woher bekommt der Dienst das Recht auf Echtzeitpriorität?][
Aus der Zeile `LimitRTPRIO=95` in der systemd-Unit.
]

== Zu Kapitel 13: Build, Tests und Messungen <antworten-13>

#fa(1)[Warum laufen im Smoke-Test alle Programme auf demselben Rechner?][
Dann ist die lokale Zeit zugleich die Masterzeit, und der Fehler des Uhrenabgleichs lässt sich exakt ausrechnen.
]
#fa(2)[Warum gehen die Attrappen der Soundkarten mit Absicht falsch?][
Echte Karten tun das auch. Mit perfekten Takten prüfte der Test den Regelkreis nicht.
]
#fa(3)[Der Smoke-Test schlägt fehl. Was prüft man als Erstes?][
Ob der Rechner ausgelastet war. Dann den Test auf einem ruhigen Rechner wiederholen, am besten im Vergleich mit einer Fassung, die bestanden hat.
]
#fa(4)[Warum reichen die gemessenen 50 µs nicht als Aussage über zwei Räume?][
Es fehlen ungleiche Laufzeiten im Netz, echte Soundkarten und die Unsicherheit der Ausgabelatenz.
]

== Zu Kapitel 14: Entscheidungen und Funde <antworten-14>

#fa(1)[Was haben F3 und F7 gemeinsam?][
Beide zählten Ereignisse, wo Zeit gemeint war. Wenn nach einer Pause alles auf einmal kommt, führt das in die Irre.
]
#fa(2)[Warum stehen in der Liste auch Funde, die nicht behoben sind?][
Damit niemand sie für neu oder für erledigt hält. Eine Liste nur mit gelösten Fällen wäre keine ehrliche Bestandsaufnahme.
]
#fa(3)[Wie ließe sich entscheiden, ob ein fehlgeschlagener Smoke-Test am Rechner liegt oder am Programm?][
Eine Fassung, die nachweislich in Ordnung war, gleichzeitig laufen lassen und unabhängig von Vergil messen, wie pünktlich der Rechner Threads weckt.
]

== Zu Kapitel 15: Grenzen und Ausblick <antworten-15>

#fa(1)[Welche Frage würde ein Versuch mit zwei echten Raspberry Pis als Erstes beantworten?][
Wie weit zwei Lautsprecher mit echten Soundkarten und echtem Netz wirklich auseinanderliegen.
]
#fa(2)[Warum müssten die Empfänger für eine Weboberfläche nicht geändert werden?][
Sie melden ihren Zustand schon und verstehen `SetLevel`. Die Oberfläche wäre nur ein weiterer Teilnehmer wie `vergil-ctl`.
]
#fa(3)[Ein Empfänger hängt am Kabel, einer am WLAN. Warum können sie trotz `Locked` auseinanderliegen?][
Im WLAN dauern Hin- und Rückweg oft verschieden lang. Die halbe Differenz geht als Fehler in den Offset ein, ohne dass der Servo es merken kann.
]
