🇧🇷 Português · [🇺🇸 English](README.en.md)

# Brisa Vídeos

Lista e reprodução de vídeos.

Faz parte do **[Brisa OS](https://github.com/Brisa-OS/brisa-os)**, sistema Linux leve e feito para toque para o
tablet Ainol Novo 7 (Allwinner A13). O desenvolvimento acontece no `brisa-os`; este repositório é uma cópia
sincronizada a cada publicação, para quem quer estudar ou reaproveitar só este programa.

## Hardware

O Brisa OS foi feito e testado em **um aparelho específico**. Em outro hardware precisa de adaptação (DTS, U-Boot,
drivers e calibração do touch são deste tablet), mas a interface, a loja e os apps independem dele: veja
[quais tablets têm mais chance](https://github.com/Brisa-OS/brisa-os/blob/main/docs/15-compatibilidade.md) e
[como portar](https://github.com/Brisa-OS/brisa-os/blob/main/docs/16-portar-para-outra-placa.md).

| Item | Peça |
|---|---|
| Tablet | **Ainol Novo 7 Rainbow** (7"), placa-mãe genérica **SC3076N_V02** (revisão V02, 2012; usada por várias marcas) |
| SoC | **Allwinner A13** (sun5i): 1 núcleo **ARM Cortex-A8** a 1 GHz, GPU **Mali-400 MP1** (Mesa/lima) |
| PMIC | X-Powers **AXP209** |
| RAM | **512 MB** DDR3 (2× SK Hynix H5TQ2G83EFR, barramento de 16 bits) |
| Armazenamento | NAND **Hynix H27UBG8T2BTR** de 4 GB (MLC, usada em modo SLC = ~2 GB) + microSD |
| Tela | LCD RGB de 7", **800×480**, backlight de LEDs |
| Touch | capacitivo, sensor LT70020A1 com controlador **Silead GSL1680** (I2C) |
| Wi-Fi | **Realtek RTL8188EUS** (USB, 802.11n; trocado pelo autor, driver `rtl8xxxu`). Original: MediaTek MT7601U |
| Bateria | 3,7 V, 2300 mAh |
| Botões | Liga, Volume −/+, Home (LRADC) |
| Conectores | micro-USB OTG (também usado no modo FEL para gravação), microSD, carregador DC, fone |

Detalhes, fotos da placa e o diário da engenharia reversa: [`docs/01-hardware.md`](https://github.com/Brisa-OS/brisa-os/blob/main/docs/01-hardware.md).

## Conteúdo

- `src/`: código-fonte (C + cairo + Xlib, usando a biblioteca comum [brisa-base](https://github.com/Brisa-OS/brisa-base));
- `Config.in` e `*.mk`: pacote do Buildroot (BR2_EXTERNAL do `brisa-os`);
- `raiz/` (quando existe): scripts que vão para o sistema com o mesmo caminho (ex.: `raiz/usr/bin/...`).

## Compilar

Dentro do `brisa-os`, o programa é compilado pelo `scripts/03-build-linux.sh`. Fora dele, num Linux com X11:

```bash
gcc -O2 -I<caminho do brisa-base> src/*.c $(pkg-config --cflags --libs cairo x11) -lm
```

## Autores

Criado em parceria por **Alan Grossi** e **Claude** (Anthropic), em 2026: o Alan define o produto, monta e testa o
hardware e aprova cada versão; o Claude, pelo Claude Code, escreve o código, os scripts de build e a documentação.
Os commits levam os dois nomes.

## Licença

GPL-3.0.
