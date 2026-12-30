#import "../../vorlage.typ": *

= Grenzen und Ausblick <kap-ausblick>

== Was noch nicht erprobt ist <kap-ausblick-offen>

Diese Liste steht am Anfang, weil sie darüber entscheidet, wie weit man den übrigen Kapiteln trauen darf.

#figure(
  table(
    columns: (1fr, 1.6fr),
    table.header[Bereich][Stand],
    [Echter Raspberry Pi], [Nicht erprobt. Gebaut und getestet wurde in Linux-Containern auf derselben Architektur.],
    [Echte Soundkarten und Räume], [Die vollständige Kette lief nur mit Attrappen und virtuellen Senken.],
    [Echtes Mikrofon], [Die Kalibrierung lief nur in einem virtuellen Raum.],
    [Windows], [Der Code ist dafür geschrieben, der aktuelle Stand aber nicht gebaut.],
    [CI], [Geschrieben, noch nie gelaufen.],
    [systemd-Dienste], [Installation und Units geprüft, die Dienste selbst nicht gestartet.],
    [Echtes WLAN], [Verluste und Zittern wurden nur künstlich erzeugt.],
  ),
  caption: [Was der Stand dieses Handbuchs nicht belegt.],
)

Der sinnvollste nächste Schritt ist daher kein neues Merkmal, sondern ein Abend mit zwei Raspberry Pis, zwei Lautsprechern und einem Mikrofon.

== Bekannte Grenzen

- *Keine Verschlüsselung, keine Anmeldung.* Nur für Netze, denen man vertraut (@kap-steuerung-sicherheit).
- *100 ms Verzögerung.* Für Musik im Raum unerheblich, für Musiker, die sich selbst hören wollen, zu viel. Zu Video passt es nur, wenn der Player das Bild entsprechend verzögert.
- *Nur 16 Bit.* Für das Hören genügt das, für die Weiterverarbeitung nicht. Der Kopf des Pakets hat ein Feld für andere Formate.
- *Nur IPv4 und nur ein Netzsegment.*
- *Ungleiche Laufzeiten bleiben unsichtbar.* Hängt ein Empfänger am Kabel und einer am WLAN, können sie um einen Teil der Laufzeitdifferenz auseinanderliegen. Die Kalibrierung mit dem Mikrofon misst auch das mit, solange sich das Netz danach nicht ändert.
- *Die Lautstärke überlebt keinen Neustart.*

== Was als Nächstes käme <kap-ausblick-ideen>

#figure(
  table(
    columns: (1.1fr, 1.6fr, auto),
    table.header[Idee][Nutzen und Weg][Aufwand],
    [Erprobung auf echten Geräten], [Zeigt, ob Vorgaben wie 100 ms und `fec = 4` passen.], [klein],
    [Lautstärke merken], [Den letzten Stand in ein Zustandsverzeichnis schreiben (`StateDirectory` in der Unit).], [klein],
    [Musikplayer als Quelle], [Unter Linux ein virtueller Ausgang von PipeWire als Eingang des Senders. Voraussichtlich genügt eine Anleitung.], [klein],
    [Weboberfläche], [Ein kleiner Dienst, der `ControlClient` benutzt. Die Empfänger bleiben, wie sie sind.], [mittel],
    [Raumgruppen], [Lautstärke für „oben“ und „unten“, als Einstellung in `vergil-ctl`.], [mittel],
    [Komprimierung mit Opus], [Rund ein Zehntel der Datenrate, hilft im WLAN. Kostet Verzögerung und einen Codec.], [groß],
    [Anmeldung], [Gemeinsamer Schlüssel und Prüfsumme je Nachricht, zuerst für den Steuerkanal.], [groß],
  ),
  caption: [Mögliche nächste Schritte, nach Aufwand geordnet.],
)

#merke[Wer etwas ändert, das die Zeit berührt, sollte vorher und nachher messen, auf demselben Rechner und unmittelbar nacheinander. Smoke-Test und `compare_playout.py` sind dafür da.]

#fragen(
  [Welche Frage würde ein Versuch mit zwei echten Raspberry Pis als Erstes beantworten?],
  [Warum müssten die Empfänger für eine Weboberfläche nicht geändert werden?],
  [Ein Empfänger hängt am Kabel, einer am WLAN. Warum können sie trotz `Locked` auseinanderliegen?],
)
