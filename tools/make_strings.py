# Generates gamedata\config\text\{eng,rus}\coop_strings.xml and rus\coop_strings_ukr.xml from one table.
import os
from xml.sax.saxutils import escape

S = [
# id, English, Russian, Ukrainian
("coop_title", "Co-op", "Кооператив", "Кооператив"),
# the menu button: its caption is the English text itself, so the regular game (which never loads this file) shows
# "Co-op" too and not an id
("Co-op", "Co-op", "Кооператив", "Кооператив"),
("coop_the_host", "The host", "Хост", "Хост"),
("coop_hud_host", "CO-OP HOST", "КООП: ХОСТ", "КООП: ХОСТ"),
("coop_hud_guest", "CO-OP GUEST", "КООП: ГОСТЬ", "КООП: ГІСТЬ"),
("coop_your_partner", "Your partner", "Ваш напарник", "Ваш напарник"),
("coop_a_player", "A player", "Игрок", "Гравець"),
# giving and trading between players
("coop_use_host_only", "Only the host can use that.", "Это может использовать только хост.", "Це може використати лише хост."),
("coop_car_host_only", "A co-op partner is driving this car.", "Этой машиной управляет напарник.", "Цією машиною керує напарник."),
("coop_stash_busy", "The backpack is not there any more.", "Рюкзака уже нет.", "Рюкзака вже немає."),
("coop_too_far_give", "Too far away to give items.", "Слишком далеко, чтобы передать вещи.", "Занадто далеко, щоб передати речі."),
("coop_gave_item", "Gave: %s", "Передано: %s", "Передано: %s"),
("coop_gave_items", "Gave %s items (%s ...)", "Передано предметов: %s (%s ...)", "Передано предметів: %s (%s ...)"),
("coop_got_item_from", "%s gave you: %s", "%s передал вам: %s", "%s передав вам: %s"),
("coop_got_items_from", "%s gave you %s items (%s ...)", "%s передал вам предметов: %s (%s ...)", "%s передав вам предметів: %s (%s ...)"),
("coop_too_far_money", "Too far away to give money.", "Слишком далеко, чтобы передать деньги.", "Занадто далеко, щоб передати гроші."),
("coop_not_enough_money", "Not enough money.", "Недостаточно денег.", "Недостатньо грошей."),
("coop_gave_money", "Gave %s RU", "Передано %s руб.", "Передано %s руб."),
("coop_got_money_from", "%s gave you %s RU", "%s передал вам %s руб.", "%s передав вам %s руб."),
("coop_already_trading", "Already trading.", "Вы уже торгуете.", "Ви вже торгуєте."),
("coop_too_far_trade", "Too far away to trade.", "Слишком далеко для торговли.", "Занадто далеко для торгівлі."),
("coop_trade_request_from", "%s wants to trade. Look at them and press Use to accept.",
 "%s хочет поторговать. Посмотрите на него и нажмите «Использовать», чтобы согласиться.",
 "%s хоче поторгувати. Подивіться на нього й натисніть «Використати», щоб погодитися."),
("coop_trade_request_sent", "Trade request sent.", "Предложение торговли отправлено.", "Пропозицію торгівлі надіслано."),
("coop_trade_cancelled", "Trade cancelled by your partner.", "Напарник отменил торговлю.", "Напарник скасував торгівлю."),
("coop_trade_done", "Trade complete.", "Сделка завершена.", "Угоду завершено."),
("coop_trade_failed", "Trade failed: the offer changed.", "Сделка сорвалась: предложение изменилось.", "Угода зірвалася: пропозиція змінилася."),
("coop_trade_too_far", "Trade cancelled: too far apart.", "Торговля отменена: вы слишком далеко друг от друга.", "Торгівлю скасовано: ви занадто далеко один від одного."),
("coop_trade_your_offer", "Your offer", "Ваше предложение", "Ваша пропозиція"),
("coop_trade_partner_offer", "Partner's offer", "Предложение напарника", "Пропозиція напарника"),
("coop_trade_money", "Money:", "Деньги:", "Гроші:"),
# session news
("coop_news_joined", "You joined the host's game as %s.", "Вы вошли в игру хоста как %s.", "Ви увійшли до гри хоста як %s."),
("coop_news_hosted", "Co-op game hosted. Friends join with your IP address (UDP port %s).",
 "Кооперативная игра создана. Друзья подключаются по вашему IP-адресу (UDP-порт %s).",
 "Кооперативну гру створено. Друзі підключаються за вашою IP-адресою (UDP-порт %s)."),
("coop_news_hosted_steam", "Co-op game hosted. Friends join with your IP address (UDP port %s), or through Steam: Join Game on you in their Steam friends list, or your Steam code %s",
 "Кооперативная игра создана. Друзья подключаются по вашему IP-адресу (UDP-порт %s) или через Steam: «Присоединиться к игре» на вас в списке друзей Steam, или ваш Steam-код %s",
 "Кооперативну гру створено. Друзі підключаються за вашою IP-адресою (UDP-порт %s) або через Steam: «Приєднатися до гри» на вас у списку друзів Steam, або ваш Steam-код %s"),
("coop_news_host_here", "%s is here.", "%s здесь.", "%s тут."),
("coop_news_player_joined", "%s joined the game.", "%s присоединился к игре.", "%s приєднався до гри."),
("coop_news_player_left", "%s left the game.", "%s покинул игру.", "%s покинув гру."),
# sleep (game time is shared: the host sleeps for everyone)
("coop_sleep_asked", "Only the host can sleep (game time is shared). The host has been asked.",
 "Спать может только хост (время в игре общее). Хосту отправлен запрос.",
 "Спати може лише хост (час у грі спільний). Хосту надіслано запит."),
("coop_sleep_wants", "%s wants to sleep. Use your sleeping bag to sleep for everyone.",
 "%s хочет поспать. Используйте спальник, чтобы поспать за всех.",
 "%s хоче поспати. Використайте спальник, щоб поспати за всіх."),
# quest rewards shared with the guest
("coop_got_money", "Got %s RU", "Получено %s руб.", "Отримано %s руб."),
("coop_got_item", "Got: %s", "Получено: %s", "Отримано: %s"),
("coop_got_item_n", "Got: %s x%s", "Получено: %s x%s", "Отримано: %s x%s"),
("coop_reward_too_much", "Not enough reward money for that.", "Награды на это не хватает.", "Нагороди на це не вистачає."),
("coop_reward_3_kinds", "You can take up to 3 kinds of items.", "Можно взять не больше 3 видов предметов.", "Можна взяти не більше 3 видів предметів."),
# talking / trading with NPCs
("coop_talk_partner_busy", "Your partner is talking to someone.", "Ваш напарник с кем-то разговаривает.", "Ваш напарник із кимось розмовляє."),
("coop_talk_cant", "Can't talk now.", "Сейчас нельзя поговорить.", "Зараз не можна поговорити."),
("coop_talk_npc_busy", "They are busy talking.", "Он занят разговором.", "Він зайнятий розмовою."),
("coop_too_far", "Too far away.", "Слишком далеко.", "Занадто далеко."),
("coop_talk_refused", "They don't want to talk.", "Он не хочет разговаривать.", "Він не хоче розмовляти."),
("coop_talk_weapon", "Put your weapon away first.", "Сначала уберите оружие.", "Спочатку сховайте зброю."),
("coop_npc_no_trade", "They don't want to trade.", "Он не хочет торговать.", "Він не хоче торгувати."),
("coop_deal_changed", "The deal changed - try again.", "Условия сделки изменились — попробуйте ещё раз.", "Умови угоди змінилися — спробуйте ще раз."),
("coop_npc_not_enough_money", "They don't have enough money.", "У него недостаточно денег.", "У нього недостатньо грошей."),
# why the host refused a guest
("coop_kick_name_in_use", "That name is already in this game.", "Это имя уже занято в этой игре.", "Це ім'я вже зайняте в цій грі."),
("coop_kick_name_claimed", "That name belongs to another player on this host.", "Это имя принадлежит другому игроку на этом хосте.", "Це ім'я належить іншому гравцеві на цьому хості."),
("coop_kick_bad_name", "Pick a name of 1-24 letters, digits, spaces, '-' or '_'.", "Имя: от 1 до 24 букв, цифр, пробелов, «-» или «_».", "Ім'я: від 1 до 24 літер, цифр, пробілів, «-» або «_»."),
("coop_kick_password", "Wrong password (it must match the host's; leave it empty if the host has none).",
 "Неверный пароль (он должен совпадать с паролем хоста; оставьте поле пустым, если у хоста пароля нет).",
 "Неправильний пароль (він має збігатися з паролем хоста; залиште поле порожнім, якщо в хоста пароля немає)."),
("coop_kick_version", "The host runs another version of the co-op mod.", "У хоста другая версия кооперативного мода.", "У хоста інша версія кооперативного мода."),
("coop_kick_game_ended", "The host's game has ended.", "Игра хоста завершена.", "Гру хоста завершено."),
("coop_kick_files", "Your game files differ from the host's: %s. Both players need the same game, mods and co-op version.",
 "Ваши файлы игры отличаются от файлов хоста: %s. У обоих игроков должны быть одинаковые игра, моды и версия кооператива.",
 "Ваші файли гри відрізняються від файлів хоста: %s. В обох гравців мають бути однакові гра, моди та версія кооперативу."),
("coop_files_build", "the co-op version", "версия кооператива", "версія кооперативу"),
("coop_files_archives", "the game archives", "архивы игры", "архіви гри"),
("coop_files_loose", "loose gamedata files (mods)", "отдельные файлы gamedata (моды)", "окремі файли gamedata (моди)"),
("coop_kick_other", "The host refused the connection.", "Хост отклонил подключение.", "Хост відхилив підключення."),
("coop_cant_reach_host", "Could not reach the host. Check the address, and that the host is in game.",
 "Не удалось связаться с хостом. Проверьте адрес и то, что хост уже в игре.",
 "Не вдалося зв'язатися з хостом. Перевірте адресу і те, що хост уже в грі."),
# the co-op panel
("coop_panel_name", "Your name (your guest character on any host)", "Ваше имя (ваш персонаж-гость на любом хосте)", "Ваше ім'я (ваш персонаж-гість на будь-якому хості)"),
("coop_panel_address", "Host address (IP, IP:port, or a Steam code)", "Адрес хоста (IP, IP:порт или Steam-код)", "Адреса хоста (IP, IP:порт або Steam-код)"),
("coop_opt_borderless", "Borderless window", "Окно без рамки", "Вікно без рамки"),
("coop_panel_steam_code", "Steam code", "Steam-код", "Steam-код"),
("coop_panel_steam_copied",
 "Your Steam join code (copied to the clipboard):\\n%s\\nSend it to your friend, then host. Friends can also click Join Game on you in their Steam friends list while their co-op game is open. Steam runs as %s: your friend needs it on Steam too.",
 "Ваш Steam-код для подключения (скопирован в буфер обмена):\\n%s\\nОтправьте его другу, затем создайте игру. Друзья также могут нажать «Присоединиться к игре» на вас в списке друзей Steam, когда их кооперативная игра открыта. Steam запущен как %s: эта игра нужна в Steam и другу.",
 "Ваш Steam-код для приєднання (скопійовано в буфер обміну):\\n%s\\nНадішліть його другові, потім створіть гру. Друзі також можуть натиснути «Приєднатися до гри» на вас у списку друзів Steam, коли їхня кооперативна гра відкрита. Steam запущено як %s: ця гра потрібна в Steam і другові."),
("coop_panel_steam_off", "No Steam join: %s", "Подключение через Steam недоступно: %s", "Приєднання через Steam недоступне: %s"),
("coop_panel_password", "Password (optional; host and guest type the same one)", "Пароль (необязательно; хост и гость вводят один и тот же)", "Пароль (необов'язково; хост і гість вводять той самий)"),
("coop_panel_show_password", "Show password", "Показать пароль", "Показати пароль"),
("coop_panel_host_save", "Host a save", "Из сохранения", "Зі збереження"),
("coop_panel_host_new", "Host new game", "Новая игра", "Нова гра"),
("coop_panel_join", "Join", "Подключиться", "Приєднатися"),
("coop_panel_help",
 "Host a save: pick the save to play; the game restarts into it, ready for a friend to join.\\nHost new game: the same, with a new game.\\nJoin: enter your name and the host's address; the game restarts and joins the host's game.\\nSteam: press Steam code and send it to your friend (no IP or ports needed), or friends click Join Game on you in Steam.",
 "Из сохранения: выберите сохранение; игра перезапустится в нём и будет ждать друга.\\nНовая игра: то же самое, но с новой игрой.\\nПодключиться: введите имя и адрес хоста; игра перезапустится и подключится к игре хоста.\\nSteam: нажмите «Steam-код» и отправьте его другу (IP и порты не нужны), или друзья нажимают «Присоединиться к игре» на вас в Steam.",
 "Зі збереження: виберіть збереження; гра перезапуститься в ньому й чекатиме на друга.\\nНова гра: те саме, але з новою грою.\\nПриєднатися: введіть ім'я та адресу хоста; гра перезапуститься й приєднається до гри хоста.\\nSteam: натисніть «Steam-код» і надішліть його другові (IP і порти не потрібні), або друзі натискають «Приєднатися до гри» на вас у Steam."),
("coop_panel_hosting", "You are hosting. Start a new game or load a save; your friend joins with your IP address (UDP port 5445 must be open).",
 "Вы хост. Начните новую игру или загрузите сохранение; друг подключается по вашему IP-адресу (UDP-порт 5445 должен быть открыт).",
 "Ви хост. Почніть нову гру або завантажте збереження; друг підключається за вашою IP-адресою (UDP-порт 5445 має бути відкритий)."),
("coop_panel_guest_of", "You are a guest of %s.", "Вы гость на %s.", "Ви гість на %s."),
("coop_panel_could_not_join", "Could not join: %s", "Не удалось подключиться: %s", "Не вдалося приєднатися: %s"),
("coop_panel_bad_save_name", "That save's name can't be hosted - rename it (no brackets or slashes).",
 "Это сохранение нельзя открыть для кооператива — переименуйте его (без скобок и косых черт).",
 "Це збереження не можна відкрити для кооперативу — перейменуйте його (без дужок і скісних рисок)."),
("coop_panel_cant_start", "Could not start the game.", "Не удалось запустить игру.", "Не вдалося запустити гру."),
("coop_panel_need_address", "Enter the host's IP address or Steam code.", "Введите IP-адрес хоста или Steam-код.", "Введіть IP-адресу хоста або Steam-код."),
("coop_need_coop_build", "Co-op needs the co-op version of the game (bin_x64_coop).", "Для кооператива нужна кооперативная версия игры (bin_x64_coop).", "Для кооперативу потрібна кооперативна версія гри (bin_x64_coop)."),
]

ids = [r[0] for r in S]
assert len(ids) == len(set(ids)), "duplicate id"
for r in S:  # every language keeps the same %s count
    assert r[1].count("%s") == r[2].count("%s") == r[3].count("%s"), r[0]

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'gamedata', 'config', 'text')  # the repo's copy (tools/deploy.sh installs it)
# The game reads its text as single bytes: Russian/Ukrainian files must be windows-1251 like the game's own (UTF-8
# shows as garbage). English is plain ASCII either way.
def write(path, col, note, enc='windows-1251'):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding=enc, newline='\r\n') as f:
        f.write(f'<?xml version="1.0" encoding="{enc}" ?>\n')
        f.write(f'<!-- COOP: the co-op mod\'s text ({note}). Generated - edit the table in make_strings.py, not this file. -->\n')
        f.write('<string_table>\n')
        for r in S:
            f.write(f'\t<string id="{r[0]}">\n\t\t<text>{escape(r[col])}</text>\n\t</string>\n')
        f.write('</string_table>\n')
write(os.path.join(root, 'eng', 'coop_strings.xml'), 1, 'English')
write(os.path.join(root, 'rus', 'coop_strings.xml'), 2, 'Russian')
write(os.path.join(root, 'rus', 'coop_strings_ukr.xml'), 3, 'Ukrainian - used with the game in Russian on a Ukrainian Windows')
print(len(S), 'strings')
