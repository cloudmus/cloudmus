"""de dictionary: English text -> translation."""

STRINGS = {'expected true or false': 'true oder false erwartet',
 'expected a whole number': 'ganze Zahl erwartet',
 'must be at least {n}': 'muss mindestens {n} sein',
 'must be at most {n}': 'darf höchstens {n} sein',
 'expected text': 'Text erwartet',
 'must be one of: {options}': 'muss einer der Werte sein: {options}',
 'no such folder': 'Ordner nicht vorhanden',
 'no such file': 'Datei nicht vorhanden',
 'unknown setting: {key}': 'unbekannte Einstellung: {key}',
 'unknown setting': 'unbekannte Einstellung',
 'values: expected an object': 'values: Objekt erwartet',
 'Download cancelled': 'Download abgebrochen',
 'Playlist not found': 'Playlist nicht gefunden',
 'Track not found': 'Titel nicht gefunden',
 '(untitled)': '(ohne Titel)',
 'Playback': 'Wiedergabe',
 'Quality': 'Qualität',
 'Applies from the next track, and to the tracks you save.': 'Gilt ab dem nächsten Titel und für gespeicherte Titel.',
 'Best available (up to 130 kbps, 256 with Premium)': 'Beste verfügbare (bis 130 kbit/s, 256 mit Premium)',
 'Up to 70 kbps': 'Bis 70 kbit/s',
 'Up to 50 kbps': 'Bis 50 kbit/s',
 'Not authenticated: call auth.start first': 'Nicht angemeldet: zuerst auth.start aufrufen',
 'Stream resolution cancelled': 'Auflösung des Streams abgebrochen',
 'Failed to resolve stream for {track}: {error}': 'Stream für {track} konnte nicht aufgelöst werden: {error}',
 'YouTube Music streaming service': 'Streamingdienst YouTube Music',
 'Liked Songs': 'Titel, die mir gefallen',
 'Track in playlist not found': 'Titel in der Playlist nicht gefunden',
 "YouTube wants to verify that you're human. Change the connection in the YouTube Music source settings and try again.":
     'YouTube möchte prüfen, ob du ein Mensch bist. Ändere die Verbindung in den Einstellungen der Quelle YouTube Music und versuche es erneut.',
 'Track not playable: {error}': 'Titel nicht abspielbar: {error}',
 'Open <a href="https://music.youtube.com">music.youtube.com</a> in your browser while signed in, open <b>DevTools → Network</b>, click any request to <code>music.youtube.com</code>, and paste its <b>Request Headers</b> (Firefox) or <b>Copy as cURL (bash)</b> (Chrome) below.': 'Öffnen '
                                                                                                                                                                                                                                                                                      'Sie '
                                                                                                                                                                                                                                                                                      '<a '
                                                                                                                                                                                                                                                                                      'href="https://music.youtube.com">music.youtube.com</a> '
                                                                                                                                                                                                                                                                                      'im '
                                                                                                                                                                                                                                                                                      'Browser, '
                                                                                                                                                                                                                                                                                      'während '
                                                                                                                                                                                                                                                                                      'Sie '
                                                                                                                                                                                                                                                                                      'angemeldet '
                                                                                                                                                                                                                                                                                      'sind, '
                                                                                                                                                                                                                                                                                      'öffnen '
                                                                                                                                                                                                                                                                                      'Sie '
                                                                                                                                                                                                                                                                                      '<b>DevTools '
                                                                                                                                                                                                                                                                                      '→ '
                                                                                                                                                                                                                                                                                      'Network</b>, '
                                                                                                                                                                                                                                                                                      'klicken '
                                                                                                                                                                                                                                                                                      'Sie '
                                                                                                                                                                                                                                                                                      'auf '
                                                                                                                                                                                                                                                                                      'eine '
                                                                                                                                                                                                                                                                                      'beliebige '
                                                                                                                                                                                                                                                                                      'Anfrage '
                                                                                                                                                                                                                                                                                      'an '
                                                                                                                                                                                                                                                                                      '<code>music.youtube.com</code> '
                                                                                                                                                                                                                                                                                      'und '
                                                                                                                                                                                                                                                                                      'fügen '
                                                                                                                                                                                                                                                                                      'Sie '
                                                                                                                                                                                                                                                                                      'unten '
                                                                                                                                                                                                                                                                                      'deren '
                                                                                                                                                                                                                                                                                      '<b>Request '
                                                                                                                                                                                                                                                                                      'Headers</b> '
                                                                                                                                                                                                                                                                                      '(Firefox) '
                                                                                                                                                                                                                                                                                      'oder '
                                                                                                                                                                                                                                                                                      '<b>Copy '
                                                                                                                                                                                                                                                                                      'as '
                                                                                                                                                                                                                                                                                      'cURL '
                                                                                                                                                                                                                                                                                      '(bash)</b> '
                                                                                                                                                                                                                                                                                      '(Chrome) '
                                                                                                                                                                                                                                                                                      'ein.',
 'Do this in a private window and close it afterwards without signing out: a browser that keeps using the same session soon makes these headers stop working.': 'Tun Sie das in einem privaten Fenster und schließen Sie es danach, ohne sich abzumelden: Ein Browser, der dieselbe Sitzung weiter nutzt, macht diese Header bald ungültig.',
 'YouTube Music has signed this session out. Sign in again.': 'YouTube Music hat diese Sitzung abgemeldet. Melden Sie sich erneut an.',
 "the service's address can't be resolved": 'die Adresse des Dienstes lässt sich nicht auflösen',
 "the service doesn't answer in time": 'der Dienst antwortet nicht rechtzeitig',
 'the connection is refused': 'die Verbindung wird abgelehnt',
 "the proxy can't be reached": 'der Proxy ist nicht erreichbar',
 'the network is unreachable': 'das Netzwerk ist nicht erreichbar',
 "a secure connection can't be made": 'eine sichere Verbindung kommt nicht zustande',
 'Get streams with your account':
     'Streams mit deinem Konto abrufen',
 "Helps when YouTube asks to verify that you're human. YouTube may restrict or ban an account used this way. Applies from the next track.":
     'Hilft, wenn YouTube eine Bestätigung verlangt, dass du ein Mensch bist. YouTube kann ein so genutztes Konto einschränken oder sperren. Gilt ab dem nächsten Titel.'}
