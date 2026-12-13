# Telegram և Notion Island-ի ներսում · 0.29.0

Telegram և Notion բաժինները ավտոմատ փորձում են բացել տեղադրված Linux ծրագրերը ընթացիկ Island-ի ներսում՝ առանց Panel-ից Floating տեղափոխվելու։ Սա փորձնական Wayland հյուրընկալում է, ոչ արդեն բաց պատուհանի տեղափոխում։

0.28.0-ում ներդրված տեսարանի ռեսուրսները մեկ GUI հոսքի վրա են։ `QQuickRenderControl`-ը տալիս է պատրաստի պատկերը, որը ցուցադրվում է Island-ի ներսում։ Տեսարանը չի տեղափոխվում Plasma-ի նկարող հոսքի մեջ։ Թաքցնելը պահում է տեսարանը, վերադառնալը շարունակում է այն, իսկ վերջնական փակելն ազատում է նրա texture provider-ները մինչև Wayland սերվերը։ Կադրում միայն փոփոխված տեսարանն է վերանկարվում՝ առավելագույնը մոտ 30 անգամ/վրկ, մինչև 2048×1536 ներքին չափով։ Սա կայունության համար է․ տեսանյութերի դեպքում CPU պատճենումն ունի ծախս, և 60 FPS չի խոստացվում։ Մկնիկի/ստեղնաշարի/Backspace/անիվի/IME մուտքը փոխանցվում է ներսի տեսարանին։ Իրական Telegram/Notion/WebEngine կապի ու քո GPU-ի փորձը պահանջում է քո Wayland աշխատասեղանը։


## Notion-ի մեկանգամյա տեղադրում

Եթե Flatpak-ն արդեն միացված է NixOS-ում, անցիր անմիջապես տեղադրման հրամանին։ Հակառակ դեպքում քո NixOS կազմաձևում ավելացրու՝

```nix
services.flatpak.enable = true;
```

Կիրառիր կազմաձևը քո սովորական rebuild հրամանով, օրինակ՝ `sudo nixos-rebuild switch`։ Եթե օգտագործում ես flake, պահիր դրա սովորական `--flake` պարամետրը։

Notion-ի Linux փաթեթը տեղադրիր՝

```bash
flatpak --user install --from https://app.linux-packages.notion.com/notion.flatpakref
```

Փաթեթի անունը ստուգելու համար՝

```bash
flatpak info com.notion.app.desktop.notion
```

Հետո նոր Island-ում ընտրիր **Notion**։ Առաջին մուտքը կատարիր ներսում երևացող Notion-ի ձևում։ Island-ը պահում է իր առանձին պրոֆիլը հաջորդ գործարկումների համար։ Հավելվածի տեղադրումը/թարմացումը Island-ն ինքնուրույն չի կատարում։

Telegram-ի համար PATH-ում պետք է լինի `telegram-desktop` կամ `Telegram`։ Telegram-ի Flatpak գործարկիչը այս տարբերակում չի ընտրվում․ նախընտրելի է NixOS-ի տեղադրված native փաթեթը։ API ID/Secret պետք չէ։

## Browser մուտքից վերադարձը

Notion-ի վերադարձի handler-ը օգտագործում է արդեն գործարկված թվային Flatpak instance-ը։ `flatpak enter <instance> /app/bin/electron-wrapper ... <notion://հղում>`-ը փոխանցում է վերադարձը նույն sandbox-ի և նույն private profile-ի ներսում։ Երկրորդ `flatpak run` չի ստեղծվում։

Native Notion-ը մեկնարկելիս օգտվողի տեղային desktop entry է ստեղծվում՝ **Notion in Dev Island** անունով, և `notion://` հղումների լռելյայն ընդունիչը ժամանակավորապես կապվում է դրան։ Browser-ի վերադարձը չի գործարկում սովորական Notion-ի պրոֆիլը․ ուղարկվում է Island-ի վերջին ակտիվացված native Notion-ին։ Վերադարձից հետո ընտրվում ու բացվում է այդ Island-ի Notion բաժինը։

Եթե browser-ը հիշել է հենց սովորական Notion-ի առանձին գործարկիչը, notion հղումների բացման հավելվածը մեկ անգամ փոխիր **Notion in Dev Island**-ի կամ համակարգի լռելյայն հավելվածի։ Հետո կրկնիր մուտքը Island-ի Notion-ից։ Մուտքի ամբողջական callback հղումը մի հրապարակիր․ այն կարող է մուտքի կոդ պարունակել։

Սկզբնական default-ը պահվում է միայն օգտվողի կարգավորումներում և վերադարձվում է **Stop**-ի/նորմալ ավարտի դեպքում։ Մյուս MIME տողերը պահպանվում են, իսկ ավելի ուշ ձեռքով փոխված default-ը չի վերագրվում։ Վերադարձի հաղորդագրությունն owner-only ժամանակավոր ֆայլով է, ընթերցելուց հետո ջնջվում է, իսկ URL-ը log չի գրվում։ Սովորական Notion-ի `notion-agents` կամ Markdown ֆայլերի կապերը չեն փոխվում։

Crash-ից հետո նախորդ հղումների ընդունիչը վերականգնելու համար՝

```bash
nix --extra-experimental-features 'nix-command flakes' run . -- --restore-notion-handler
```

Եթե MIME կարգավորումը declarative/symlink է, Island-ը չի վերագրում այն․ պատճառը ցույց է տալիս ներքևի կարգավիճակում։ Իրական browser callback-ը և login-ի հաջող ավարտը դեռ պետք է ստուգել քո KDE-ում։

## Պատուհանի կոճակները

Island-ը հուշում է server-side decoration և հիմնական պատուհանին տալիս իր վիրտուալ էկրանի ներսի fullscreen վիճակը։ Telegram/Notion-ի minimize/maximize/fullscreen հարցումները վերաբերում են միայն այդ տարածքին։ Qt-ի արտաքին decoration-ը անջատված է։ **Fit / Stop / Web**-ը հասանելի են **•••** ընտրացանկից։ Հավելվածի սեփական HTML կամ պատվերով title bar-ը կարող է չհետևել decoration հուշումներին․ դա պետք է ստուգել տվյալ հավելվածում։ Բովանդակությունը պատահական pixel-ներով չի կտրվում։

## Վարքը

- Բաժին մտնելը մեկնարկում է հավելվածը մեկ անգամ, եթե այն արդեն չի աշխատում։
- Բաժինը փոխելը կամ Island-ը ծալելը պահում է նույն օրինակը։
- **Stop**-ը կանգնեցնում է միայն Island-ի մեկնարկած օրինակը և նույն այցելության ընթացքում ավտոմատ չի վերաբացում։ **Retry** կամ բաժին նորից մտնելը նոր փորձ են։
- **Fit**-ը կրկին ուղարկում է տեսանելի տարածքի չափը։
- **Web**-ը բացում է վեբ տարբերակը նույն գործող Panel կամ Floating Island-ի ներսում։ WebEngine-ը մեկուսացված ծառայողական պրոցեսով է՝ ներքին Wayland ցուցադրիչին միացված։ Ռեժիմը չի փոխվում։
- Բացվելու/փակվելու անիմացիաներ չկան․ պահպանված motion style-ը փոխում է միայն էջերի անցումները։

## Պահպանվող տվյալները

Սովորական XDG տեղադրության դեպքում՝

- Telegram՝ `~/.local/share/dev-island/telegram-native/<hash>/`
- Notion՝ `~/.local/share/dev-island/notion-native/<hash>/`

Hash-ը տարբերում է config-ը և Panel/Floating դերը։ Telegram-ի 0.20.0 պրոֆիլի տեղը պահպանված է։ Սովորական Telegram-ի tdata-ն չենք կարդում/պատճենում։ Notion-ը ստանում է առանձին user-data-dir և XDG config/cache/data ուղիներ։ Երկու ռեժիմների մուտքերն առանձին են։

## Փորձի սահմանները

Պարտադիր են Qt Wayland Compositor և Qt Quick OpenGL renderer։ Հավելվածը գործարկվում է միայն Island-ի private socket-ի պատրաստ լինելուց հետո։ Notion-ի Flatpak-ն ստանում է այդ socket-ը՝ առանց X11 fallback-ի։ Chromium sandbox-ը չի անջատվում։ Stop-ի համար պահվում է հենց գործարկված Flatpak-ի թվային instance ID-ն․ սովորական Notion-ը application ID-ով փակելու հրաման չի ուղարկվում։

Տեղային ստուգումները հաստատում են QML բեռնումը, գործարկման պլանը, profile/display մեկուսացումը, renderer/socket ստուգումները, ավտոմատ մեկնարկի lifecycle-ը և պանելի երկրաչափության վերականգնումը։ Այստեղ Unix socket-ները սահմանափակված են․ **իրական Telegram/Notion պատուհանների ցուցադրումը, մուտքը, ստեղնաշարը, portal-ները և GPU աշխատանքը դեռ պետք է ստուգել քո KDE-ում**։ Desktop clipboard-ի երկկողմանի bridge և լիարժեք window-manager հնարավորություններ դեռ չկան։ Սխալի դեպքում օգտագործիր Stop/Retry կամ Web։

Աղբյուրներ՝ [Notion Linux փաթեթ](https://app.linux-packages.notion.com/), [Flatpak հրամաններ](https://docs.flatpak.org/en/latest/flatpak-command-reference.html), [NixOS Flatpak](https://wiki.nixos.org/wiki/Flatpak), [Telegram գործարկման պարամետրեր](https://github.com/telegramdesktop/tdesktop/wiki/Command-Line-Switches)։
