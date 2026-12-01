"""be dictionary: English text -> translation."""

STRINGS = {'expected true or false': 'чакаецца true або false',
 'expected a whole number': 'чакаецца цэлы лік',
 'must be at least {n}': 'павінна быць не менш за {n}',
 'must be at most {n}': 'павінна быць не больш за {n}',
 'expected text': 'чакаецца тэкст',
 'must be one of: {options}': 'павінна быць адным з: {options}',
 'no such folder': 'такой тэчкі няма',
 'no such file': 'такога файла няма',
 'unknown setting: {key}': 'невядомая налада: {key}',
 'unknown setting': 'невядомая налада',
 'values: expected an object': 'values: чакаецца аб’ект',
 'Download cancelled': 'Спампоўка скасавана',
 'Playlist not found': 'Плэйліст не знойдзены',
 'Track not found': 'Трэк не знойдзены',
 '(untitled)': '(без назвы)',
 'Playback': 'Прайграванне',
 'Quality': 'Якасць',
 'Applies from the next track, and to the tracks you save.': 'Прымяняецца з наступнага трэка і да трэкаў, якія вы захоўваеце.',
 'Best available (up to 130 kbps, 256 with Premium)': 'Найлепшая з даступных (да 130 кбіт/с, 256 з Premium)',
 'Up to 70 kbps': 'Да 70 кбіт/с',
 'Up to 50 kbps': 'Да 50 кбіт/с',
 'Not authenticated: call auth.start first': 'Уваход не выкананы: спачатку выклічце auth.start',
 'Stream resolution cancelled': 'Атрыманне струменя скасавана',
 'Failed to resolve stream for {track}: {error}': 'Не ўдалося атрымаць струмень для {track}: {error}',
 'YouTube Music streaming service': 'Стрымінгавы сэрвіс YouTube Music',
 'Liked Songs': 'Песні, што спадабаліся',
 'Track in playlist not found': 'Трэк у плэйлісце не знойдзены',
 "YouTube wants to verify that you're human. Change the connection in the YouTube Music source settings and try again.":
     'YouTube просіць пацвердзіць, што вы чалавек. Змяніце падключэнне ў наладах крыніцы YouTube Music і паспрабуйце зноў.',
 'Track not playable: {error}': 'Трэк немагчыма прайграць: {error}',
 'Open <a href="https://music.youtube.com">music.youtube.com</a> in your browser while signed in, open <b>DevTools → Network</b>, click any request to <code>music.youtube.com</code>, and paste its <b>Request Headers</b> (Firefox) or <b>Copy as cURL (bash)</b> (Chrome) below.': 'Адкрыйце '
                                                                                                                                                                                                                                                                                      '<a '
                                                                                                                                                                                                                                                                                      'href="https://music.youtube.com">music.youtube.com</a> '
                                                                                                                                                                                                                                                                                      'у '
                                                                                                                                                                                                                                                                                      'браўзеры, '
                                                                                                                                                                                                                                                                                      'увайшоўшы '
                                                                                                                                                                                                                                                                                      'ў '
                                                                                                                                                                                                                                                                                      'акаўнт, '
                                                                                                                                                                                                                                                                                      'адкрыйце '
                                                                                                                                                                                                                                                                                      '<b>DevTools '
                                                                                                                                                                                                                                                                                      '→ '
                                                                                                                                                                                                                                                                                      'Network</b>, '
                                                                                                                                                                                                                                                                                      'націсніце '
                                                                                                                                                                                                                                                                                      'на '
                                                                                                                                                                                                                                                                                      'любы '
                                                                                                                                                                                                                                                                                      'запыт '
                                                                                                                                                                                                                                                                                      'да '
                                                                                                                                                                                                                                                                                      '<code>music.youtube.com</code> '
                                                                                                                                                                                                                                                                                      'і '
                                                                                                                                                                                                                                                                                      'ўстаўце '
                                                                                                                                                                                                                                                                                      'ніжэй '
                                                                                                                                                                                                                                                                                      'яго '
                                                                                                                                                                                                                                                                                      '<b>Request '
                                                                                                                                                                                                                                                                                      'Headers</b> '
                                                                                                                                                                                                                                                                                      '(Firefox) '
                                                                                                                                                                                                                                                                                      'або '
                                                                                                                                                                                                                                                                                      '<b>Copy '
                                                                                                                                                                                                                                                                                      'as '
                                                                                                                                                                                                                                                                                      'cURL '
                                                                                                                                                                                                                                                                                      '(bash)</b> '
                                                                                                                                                                                                                                                                                      '(Chrome).',
 'Do this in a private window and close it afterwards without signing out: a browser that keeps using the same session soon makes these headers stop working.': 'Рабіце гэта ў прыватным акне і потым закрыйце яго, не выходзячы з акаўнта: браўзер, які працягвае карыстацца той самай сесіяй, неўзабаве робіць гэтыя загалоўкі несапраўднымі.',
 'YouTube Music has signed this session out. Sign in again.': 'YouTube Music завяршыў гэты сеанс. Увайдзіце зноў.',
 "the service's address can't be resolved": 'не ўдаецца знайсці адрас сэрвісу',
 "the service doesn't answer in time": 'сэрвіс не адказвае своечасова',
 'the connection is refused': 'злучэнне адхілена',
 "the proxy can't be reached": 'проксі недаступны',
 'the network is unreachable': 'сетка недаступная',
 "a secure connection can't be made": 'не ўдаецца ўсталяваць абароненае злучэнне',
 'Get streams with your account':
     'Атрымліваць патокі ад імя ўліковага запісу',
 "Helps when YouTube asks to verify that you're human. YouTube may restrict or ban an account used this way. Applies from the next track.":
     'Дапамагае, калі YouTube просіць пацвердзіць, што вы чалавек. YouTube можа абмежаваць або заблакіраваць уліковы запіс, які так выкарыстоўваецца. Ужыецца з наступнага трэка.'}
