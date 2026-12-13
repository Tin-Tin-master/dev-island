<h1 align="center"><img src="preview/dev-island-banner.svg" width="100%" alt="Dev Island — Linux և KDE Plasma 6"></h1>

<p align="center"><strong>Երաժշտությունդ, հավելվածներդ ու տերմինալդ՝ մեկ տեղում։</strong><br>
Բացիր Island-ը Linux-ի աշխատասեղանին կամ պահիր այն KDE Plasma-ի պանելում։</p>

<p align="center">
  <a href="#install">Տեղադրում</a> &nbsp;·&nbsp;
  <a href="#tour">Շրջայց</a> &nbsp;·&nbsp;
  <a href="#appearance">Տեսքեր</a> &nbsp;·&nbsp;
  <a href="https://github.com/Tin-Tin-master/dev-island/releases/tag/v0.35.0">Թողարկում 0.35.0 ↗</a>
</p>

<a id="install"></a>

## Տեղադրում մեկ հրամանով

### Ubuntu, Fedora և այլ Linux համակարգեր · Floating պատուհան

[Ներբեռնիր Linux-ի տեղադրիչը](https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/install-linux.sh) և գործարկիր այն որպես սովորական օգտատեր։ Կամ ներբեռնի՛ր և գործարկի՛ր մեկ հրամանով՝

```bash
curl -fL 'https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/install-linux.sh' -o install-linux.sh && bash install-linux.sh
```

Հավելվածների ցանկում ընտրիր **Dev Island (Floating)**։ Այն բացվում է սովորական պատուհանով։ Այս ռեժիմի համար KDE պետք չէ։

- **Պահանջներ․** գրաֆիկական Linux աշխատասեղան, ինտերնետ և ազատ տարածք ծրագրի ու կախվածությունների համար։ x86_64-ի տեղադրված փաթեթը կախվածություններով մոտ 4.1 ԳիԲ է։ Կառուցման ժամանակ կարող է ավելի շատ տեղ պահանջվել։
- **Եթե Nix չկա**, տեղադրիչը systemd համակարգում առաջարկում է տեղադրել Nix փաթեթների կառավարիչը։ Այդ քայլը կարող է ադմինիստրատորի գաղտնաբառ պահանջել։ Մաքուր Ubuntu 22.04-ում առանձին փորձարկվել է պաշտոնական Nix 2.36.0-ի տեղադրումն ու ծառայության մեկնարկը։ Եթե Nix-ն արդեն կա, օգտագործվում է եղածը։ [Nix-ի պաշտոնական տեղադրիչ](https://github.com/NixOS/nix-installer)
- **Համատեղելիություն․** Ubuntu 22.04 և Fedora 44 x86_64 մեկուսացված միջավայրերում ստուգվել են տեղադրումն ու Floating պատուհանի բացվելը վիրտուալ X11 էկրանին՝ պատրաստ Nix ծառայությամբ։ ARM64-ը, Wayland-ը և ձայնային գործառույթներն այս միջավայրերում չեն փորձարկվել։

### NixOS և KDE Plasma 6 · Panel կամ Floating

Բացիր **Konsole**-ը և գործարկիր՝

```bash
nix --extra-experimental-features 'nix-command flakes' profile install --option cores 4 \
  'https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/dev-island-0.35.0-install.tar.gz#default'
```

Հավելվածների ցանկից բացիր **Dev Island** կամ մուտքագրիր `dev-island --show`։

<details>
<summary>Տեղադրում արդեն ներբեռնած արխիվից</summary>

Պահիր [տեղադրման ֆայլը](https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/dev-island-0.35.0-install.tar.gz) `~/Downloads` պանակում և գործարկիր՝

```bash
nix --extra-experimental-features 'nix-command flakes' profile install --option cores 4 \
  "tarball+file://$HOME/Downloads/dev-island-0.35.0-install.tar.gz#default"
```

</details>

<a id="tour"></a>

## Շրջայց Island-ում

[![Dev Island-ի Main էջը՝ ձախում համակարգի ցուցիչները, աջում հավելվածներն ու դյուրանցումները](preview/main-menu.png)](preview/main-menu.png)

*Main էջը փորձնական տվյալներով։ Սեղմիր նկարը՝ մեծացնելու համար։*

| Ուզում ես… | Բացիր |
| :--- | :--- |
| Նայել օրացույցը, օգտվել փոխանակման բուֆերից կամ գտնել հաճախ օգտագործվող դյուրանցումը | **Main** |
| Telegram-ն ու Notion-ը պահել կողք կողքի կամ ավելացնել քո հավելվածը | **+ → Add installed application…** |
| Կառավարել նվագարկումը կամ հրաման գործարկել Island-ից | **Music** կամ **Terminal** |
| Ձայնով խնդրել «Открывай Telegram» կամ զրուցել քո հաշվին միացված Hermes-ի հետ | **Jarvis**․ խոսքի ճանաչումն ու ձայնային ընթերցումը կարող են աշխատել տեղում։ |

<a id="appearance"></a>

## Պանելում կամ առանձին պատուհանով

**Panel** ռեժիմում Island-ը բացվում է հենց Plasma-ի պանելում։ **Floating** ռեժիմն ընտրիր, երբ ուզում ես այն պահել առանձին պատուհանում։

| Դյուրանցումներ՝ երեք սյունակով | Coucou՝ երկու սյունակով քարտեր |
| :---: | :---: |
| [![Դյուրանցումների երեք հավասար սյունակ](preview/equal-shortcuts.png)](preview/equal-shortcuts.png) | [![Դյուրանցումների քարտերը Coucou տեսքով](preview/coucou.png)](preview/coucou.png) |

---

[MIT լիցենզիա](LICENSE) · [Երրորդ կողմերի բաղադրիչներ և լիցենզիաներ](third_party/) · [NixOS-ի հայերեն ուղեցույց](https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/Dev-Island-0.35.0-Install-HY.txt)
