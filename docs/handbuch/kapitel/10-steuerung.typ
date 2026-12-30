#import "../../vorlage.typ": *

= Suche und Steuerung <kap-steuerung>

Ein Gerät im Regal hat weder Bildschirm noch Tastatur. Es soll nach dem Einschalten spielen und sich aus der Ferne leiser stellen lassen. Dafür gibt es neben Audio und Uhren eine dritte Gruppe: `239.255.0.3:12347`.

== Alle sagen, wer sie sind <kap-steuerung-meldungen>

Sender und Empfänger melden sich einmal je Sekunde. Niemand antwortet darauf, niemand führt eine Liste von Teilnehmern. Wer etwas wissen will, hört eine gute Sekunde lang zu.

#auszug("include/control_message.h", "struct SenderAnnounce {", davor: 2)

Ein Empfänger ohne Einstellungen wartet auf die erste Meldung eines Senders. Sie nennt ihm Audio- und Uhrengruppe. Auf welcher Netzwerkschnittstelle die Meldung ankam, sagt ihm, wo er den Gruppen beitreten muss:

#auszug("receiver/receiver_agent.cpp", "    if (const auto* sender = std::get_if<control::SenderAnnounce>(&message)) {", markiert: (".iface = from",))

Abtastrate und Kanalzahl stehen zwar auch in der Meldung, der Empfänger nimmt sie aber aus dem ersten Audiopaket. So ist sicher, dass wirklich Pakete ankommen.

Wer `-m`, `-p`, `--clockGroup` oder `--clockPort` angibt, schaltet die Suche ab. Der Empfänger benutzt dann genau diese Adressen.

== Eine Schnittstelle, ein Socket

Ein Rechner kann in mehreren Netzen zugleich sein, etwa über Kabel und WLAN. `ControlChannel` öffnet deshalb je Schnittstelle einen eigenen Socket. Nur so weiß er, *woher* eine Nachricht kam.

Schnittstellen kommen und gehen, vor allem beim Hochfahren eines Raspberry Pi, wenn der Dienst schneller ist als das WLAN. Alle fünf Sekunden sieht der Kanal nach, ob neue da sind.

#vorsicht[Unter Linux bekommt ein Socket ab Werk die Datagramme *aller* Gruppen, denen *irgendein* Programm auf dem Rechner beigetreten ist, egal auf welcher Schnittstelle. Die Zuordnung „ein Socket, ein Netz“ wäre damit wertlos. Vergil schaltet das mit `IP_MULTICAST_ALL = 0` ab (@kap-entscheidungen, F5).]

== Lautstärke stellen <kap-steuerung-lautstaerke>

#figure(
  sequenz(
    (([`vergil-ctl`], farbe.nutzer), ([Empfänger „bad“], farbe.empfang)),
    (
      (0, 1, [`SetLevel` bad, 40 %], farbe.steuerung),
      (1, 1, [`Gain` umstellen], farbe.audio),
      (1, 0, [`ReceiverAnnounce` bad, 40 %], farbe.steuerung),
      (0, 0, [stimmt überein: fertig], farbe.empfang),
      (none, none, [geht eine Nachricht verloren]),
      (0, 1, [nach 200 ms noch einmal], farbe.steuerung),
      (1, 0, [Meldung, auch wenn sich nichts änderte], farbe.steuerung),
    ),
    breite: 7.5, abstand: 0.68,
  ),
  caption: [Ein Befehl ohne eigene Bestätigung. Die ohnehin vorhandene Meldung ist der Beweis.],
)

UDP verspricht nichts, also muss das Programm prüfen, ob der Befehl ankam. Eine eigene Bestätigung wäre möglich, ist aber unnötig. Der Empfänger meldet seinen Zustand ohnehin, nach einem Befehl sogar sofort. `vergil-ctl` wiederholt den Befehl alle 200 ms, bis die Meldung den gewünschten Stand zeigt, und gibt nach 2,5 Sekunden auf:

#auszug("control/control_client.cpp", "    while (!targets.empty() &&", markiert: ("channel_.send(", "hasLevel("))

Zwei Feinheiten machen das zuverlässig. Vor dem ersten Senden vergisst der Client, was er über das Ziel wusste; sonst könnte eine alte Meldung einen Erfolg vortäuschen, obwohl das Gerät längst aus ist. Und der Befehl nennt den *Zielwert*, nicht „lauter“ oder „leiser“. Kommt er doppelt an, schadet es nicht.

Antwortet ein Empfänger nicht, sagt `vergil-ctl` das und endet mit Code 4. Die Lautstärke gilt bis zum nächsten Start. Dann zählt wieder `volume` aus der Konfiguration.

== Mehrere Sender <kap-steuerung-mehrere>

Zwei Ströme im selben Netz brauchen eigene Gruppen und eigene Namen:

```console
$ vergil-sender --name studio
$ vergil-sender --name dach --multicastGroup 239.255.1.1 --clockGroup 239.255.1.2
$ vergil-receiver --sender dach
```

Vergisst man das, merkt es der Sender. Jeder Lauf hat eine zufällige Kennung. Hört ein Sender die Meldung eines anderen mit demselben Namen oder denselben Gruppen, gibt er einmal eine Warnung aus. Ein Empfänger, der trotzdem zwei Ströme auf einer Gruppe hört, bleibt beim ersten (@kap-empfang).

== Sicherheit <kap-steuerung-sicherheit>

Es gibt keine Anmeldung. Wer im selben Netz ist, kann Lautstärken ändern, mithören und sich als Sender ausgeben. Für ein Heimnetz ist das vertretbar, für ein offenes Netz nicht.

Begrenzt ist der Schaden durch das, was das Protokoll *nicht* kann: keine Dateien lesen, keine Programme starten, keine Einstellungen dauerhaft ändern. Der Decoder prüft jede Länge, bevor er liest, und nimmt keine Namen mit Steuerzeichen an. Die Dienste laufen mit wenigen Rechten (@kap-betrieb-dienst). Die Pakete verlassen wegen der Reichweite 1 das lokale Netz nicht.

#entscheidung(
  [Ein eigener Steuerkanal statt mDNS und HTTP],
  lage: [Empfänger sollen Sender finden, und jemand soll die Lautstärke stellen können.],
  optionen: [(a) mDNS für die Suche und ein kleiner Webserver für die Steuerung. (b) Ein weiteres kleines Multicast-Protokoll.],
  wahl: [(b). Multicast muss ohnehin funktionieren, sonst käme auch kein Ton an. mDNS bräuchte je Betriebssystem einen anderen Dienst, HTTP einen Server in jedem Empfänger. So genügen eine Nachricht je Sekunde und eine Datei Code. Eine Weboberfläche ließe sich später davorsetzen, ohne die Empfänger zu ändern.],
  beleg: [#ort("include/control_message.h", "// How senders, receivers and vergil-ctl find and talk"), #ort("include/control_channel.h", "class ControlChannel {")],
)

#fragen(
  [Woher weiß ein Empfänger mit zwei Netzwerkkarten, auf welcher er dem Audiostrom beitreten muss?],
  [Warum braucht `SetLevel` keine eigene Bestätigung?],
  [Warum heißt der Befehl „setze auf 40“ und nicht „10 leiser“?],
  [Was kann ein Fremder im selben Netz anrichten, was nicht?],
)
