"""Generate a markdown font preview page and images for SD font families."""
import argparse
import sys
import urllib.parse
import urllib.request
from pathlib import Path
from typing import Optional

import yaml
from PIL import Image, ImageDraw, ImageFont, features

REPO_ROOT = Path(__file__).resolve().parent.parent
ROOT = REPO_ROOT / 'assets' / 'sd-fonts'
OUTPUT_DIR = REPO_ROOT / 'docs' / 'images' / 'sd-font-previews'
MD_PATH = REPO_ROOT / 'docs' / 'sd-fonts-preview.md'
YAML_PATH = REPO_ROOT / 'lib' / 'EpdFont' / 'scripts' / 'sd-fonts.yaml'
DOWNLOADED_DIR = REPO_ROOT / 'lib' / 'EpdFont' / 'scripts' / 'downloaded_fonts'
INSTANCED_DIR = REPO_ROOT / 'lib' / 'EpdFont' / 'scripts' / 'instanced_fonts'
CACHE_DIR = Path(__file__).resolve().parent / 'font-cache'

NON_READING_FORMATS = {'uipack', 'language', 'hyphenation'}

DEFAULT_SAMPLE = ('Everyone has the right to freedom of thought...', 'ltr', 'en')

# Sample phrases from UDHR Article 18 in each script/language so each preview
# demonstrates the glyphs actually targeted by that font subset.
CHARSET_SAMPLES: dict[str, tuple[str, str, str]] = {
    'ja': ('すべて人は、思想、良心及び宗教の自由を有する。', 'ltr', 'ja'),
    'zh-Hans': ('人人有思想、良心和宗教自由的权利。', 'ltr', 'zh-Hans'),
    'zh-Hant': ('人人有思想、良心和宗教自由的權利。', 'ltr', 'zh-Hant'),
    'ko': ('모든 사람은 사상, 양심 및 종교의 자유에 대한 권리를 가진다.', 'ltr', 'ko'),
}

SCRIPT_SAMPLES: dict[str, tuple[str, str, str]] = {
    'Devanagari': ('प्रत्येक व्यक्ति को विचार, अंतरात्मा और धर्म की स्वतंत्रता है।', 'ltr', 'hi'),
    'Bengali': ('প্রত্যেক মানুষেরই চিন্তা, বিবেক ও ধর্মের স্বাধীনতার অধিকার আছে।', 'ltr', 'bn'),
    'Gurmukhi': ('ਹਰ ਕਿਸੇ ਨੂੰ ਵਿਚਾਰ, ਜ਼ਮੀਰ ਅਤੇ ਧਰਮ ਦੀ ਆਜ਼ਾਦੀ ਦਾ ਅਧਿਕਾਰ ਹੈ।', 'ltr', 'pa'),
    'Gujarati': ('દરેક વ્યક્તિને વિચાર, અંતરાત્મા અને ધર્મની સ્વતંત્રતાનો અધિકાર છે.', 'ltr', 'gu'),
    'Oriya': ('ପ୍ରତ୍ୟେକ ବ୍ୟକ୍ତିର ଚିନ୍ତା, ବିବେକ ଓ ଧର୍ମର ସ୍ୱାଧୀନତାର ଅଧିକାର ଅଛି।', 'ltr', 'or'),
    'Tamil': ('எல்லோருக்கும் சிந்தனை சுதந்திர உரிமை உண்டு.', 'ltr', 'ta'),
    'Telugu': ('ప్రతి వ్యక్తికీ ఆలోచన, అంతరాత్మ మరియు మత స్వేచ్ఛ హక్కు కలదు.', 'ltr', 'te'),
    'Kannada': ('ಪ್ರತಿಯೊಬ್ಬರಿಗೂ ವಿಚಾರ, ಅಂತಃಕರಣ, ಧರ್ಮದ ಸ್ವಾತಂತ್ರ್ಯದ ಹಕ್ಕಿದೆ.', 'ltr', 'kn'),
    'Malayalam': ('ഏതൊരാൾക്കും ചിന്ത, മനസ്സാക്ഷി സ്വാതന്ത്ര്യമുണ്ട്.', 'ltr', 'ml'),
    'Sinhala': ('සෑම අයෙකුටම සිතීමේ හා ආගමික නිදහස ඇත.', 'ltr', 'si'),
    'Arabic': ('لكل شخص حق في حرية الفكر والوجدان والدين.', 'rtl', 'ar'),
    'Hebrew': ('כל אדם זכאי לחירות המחשבה, המצפון והדת.', 'rtl', 'he'),
    'Myanmar': ('လူတိုင်းတွင် လွတ်လပ်စွာ တွေးခေါ်ကြံဆနိုင်ခွင့် ရှိသည်။', 'ltr', 'my'),
}

DEFAULT_FONT_SIZE = 28
IMAGE_SIZE = (1080, 220)
LEFT_MARGIN = 20
RIGHT_MARGIN = 20


def download_font(url: str, cache_dir: Path) -> Path:
    cache_dir.mkdir(parents=True, exist_ok=True)
    parsed = urllib.parse.urlparse(url)
    filename = urllib.parse.unquote(Path(parsed.path).name)
    output_path = cache_dir / filename
    if not output_path.exists():
        print(f'Downloading {url}...')
        urllib.request.urlretrieve(url, output_path)
    return output_path


def resolve_instanced_font_path(family_name: str, style_name: str) -> Optional[Path]:
    instanced_dir = INSTANCED_DIR / family_name
    if not instanced_dir.exists():
        return None
    matches = sorted(instanced_dir.glob(f'{style_name}*.ttf'))
    return matches[0] if matches else None


def resolve_shipped_outline_font(family_name: str) -> Optional[Path]:
    family_dir = ROOT / family_name
    if not family_dir.exists():
        return None
    for pattern in ('*-Regular.ttf', '*-Regular.otf', '*.ttf', '*.otf'):
        matches = sorted(family_dir.glob(pattern))
        if matches:
            return matches[0]
    return None


def resolve_font_path(family_name: str, family_map: dict) -> Optional[Path]:
    family = family_map.get(family_name)

    # Shipped outline families (.otf CJK subsets and .ttf merged script fonts)
    # live directly in assets/sd-fonts/<family>/ — render with the exact shipped file.
    if family is None or family.get('format') in ('otf', 'ttf'):
        shipped = resolve_shipped_outline_font(family_name)
        if shipped is not None:
            return shipped

    if family is None:
        return None

    styles = family.get('styles', {})
    regular = styles.get('regular') or next(iter(styles.values()), None)
    if regular is None:
        return None

    if 'path' in regular:
        local_path = REPO_ROOT / 'lib' / 'EpdFont' / regular['path']
        if local_path.exists():
            return local_path

    instanced = resolve_instanced_font_path(family_name, 'regular')
    if instanced is not None:
        return instanced

    if 'url' in regular:
        filename = urllib.parse.unquote(Path(urllib.parse.urlparse(regular['url']).path).name)
        downloaded = DOWNLOADED_DIR / family_name / filename
        if downloaded.exists():
            return downloaded
        return download_font(regular['url'], CACHE_DIR)
    return None


def sample_for_family(family_name: str, family_meta: Optional[dict]) -> tuple[str, str, str]:
    if family_meta is not None:
        charset = family_meta.get('charset')
        if charset in CHARSET_SAMPLES:
            return CHARSET_SAMPLES[charset]

    for script_suffix, sample in SCRIPT_SAMPLES.items():
        if family_name.endswith(script_suffix):
            return sample

    return DEFAULT_SAMPLE


def check_glyph_coverage(font_path: Path, text: str) -> list[str]:
    try:
        from fontTools.ttLib import TTFont
    except ImportError:
        return []
    tt = TTFont(font_path)
    cmap = tt.getBestCmap() or {}
    return [ch for ch in text if ord(ch) not in cmap]


def render_preview(
    family_name: str,
    font_path: Path,
    sample_text: str,
    direction: str,
    language: str,
    output_file: Path,
) -> None:
    font = ImageFont.truetype(str(font_path), DEFAULT_FONT_SIZE)
    prefix = f'{family_name} - '
    image = Image.new('RGB', IMAGE_SIZE, color=(255, 255, 255))
    draw = ImageDraw.Draw(image)

    raqm_kwargs = {'language': language} if features.check('raqm') else {}

    if direction == 'rtl' and features.check('raqm'):
        # Keep the Latin family name LTR on the left and shape the RTL phrase
        # independently so punctuation and letter joining follow RTL rules,
        # aligned on the same baseline.
        prefix_bbox = draw.textbbox((0, 0), prefix, font=font, anchor='ls', direction='ltr')
        prefix_advance = draw.textlength(prefix, font=font, direction='ltr')
        sample_bbox = draw.textbbox(
            (0, 0), sample_text, font=font, anchor='ls', direction='rtl', **raqm_kwargs
        )
        top = min(prefix_bbox[1], sample_bbox[1])
        bottom = max(prefix_bbox[3], sample_bbox[3])
        total_width = prefix_advance + (sample_bbox[2] - sample_bbox[0])
        baseline_y = (IMAGE_SIZE[1] - (bottom - top)) // 2 - top

        draw.text((LEFT_MARGIN, baseline_y), prefix, fill='black', font=font, anchor='ls', direction='ltr')
        sample_x = LEFT_MARGIN + prefix_advance - sample_bbox[0]
        draw.text(
            (sample_x, baseline_y),
            sample_text,
            fill='black',
            font=font,
            anchor='ls',
            direction='rtl',
            **raqm_kwargs,
        )
    else:
        text = prefix + sample_text
        kwargs = {'direction': 'ltr', **raqm_kwargs} if features.check('raqm') else {}
        bbox = draw.textbbox((0, 0), text, font=font, **kwargs)
        total_width = bbox[2] - bbox[0]
        text_height = bbox[3] - bbox[1]
        x = LEFT_MARGIN - bbox[0]
        y = (IMAGE_SIZE[1] - text_height) // 2 - bbox[1]
        draw.text((x, y), text, fill='black', font=font, **kwargs)

    max_width = IMAGE_SIZE[0] - LEFT_MARGIN - RIGHT_MARGIN
    if total_width > max_width:
        print(
            f'Warning: preview for {family_name} is {total_width:.0f}px wide (exceeds {max_width}px).',
            file=sys.stderr,
        )

    image.save(output_file)


def build_markdown(
    reading_families: list[str],
    family_map: dict,
    all_dirs: list[str],
) -> str:
    ui_packs = sorted(
        name for name in all_dirs if family_map.get(name, {}).get('format') == 'uipack'
    )
    lang_packs = sorted(
        name for name in all_dirs if family_map.get(name, {}).get('format') == 'language'
    )
    hyph_packs = sorted(
        name for name in all_dirs if family_map.get(name, {}).get('format') == 'hyphenation'
    )
    missing_previews = [
        name for name in reading_families if not (OUTPUT_DIR / f'{name}.png').exists()
    ]

    lines = [
        '# SD Font Preview',
        '',
        (
            f'This page lists the {len(reading_families)} reading font families in the Font Manager '
            'catalog (`assets/sd-fonts`) and embeds a rendered preview image for each family. '
            'Non-Latin families render sample text in their intended script.'
        ),
        '',
        (
            'You can also use your own TrueType (`.ttf`) or OpenType (`.otf`) fonts: upload them via '
            '**Upload a font** in the web interface\'s [Font Manager](webserver.md#8-font-manager) '
            '(or place them in `/.crosspoint/fonts/<Family>/` on the SD card), and the reader will '
            'render them at any size.'
        ),
        '',
    ]

    if missing_previews:
        lines.append(f'Families with no preview image yet: {", ".join(missing_previews)}.')
        lines.append('')

    ui_list = ', '.join(f'`{name}`' for name in ui_packs)
    lines.extend([
        (
            f'Besides reading font families, `assets/sd-fonts/` also holds the '
            f'{len(ui_packs)} CJK UI packs ({ui_list}), '
            f'{len(lang_packs)} `Language-*` interface packs, and '
            f'{len(hyph_packs)} `Hyphenation-*` packs.'
        ),
        '',
        (
            'The previews are generated by `scripts/generate_sd_font_previews.py` from '
            '`lib/EpdFont/scripts/sd-fonts.yaml` and the shipped font files under `assets/sd-fonts/`.'
        ),
        '',
        '| Font Family | Preview |',
        '|---|---|',
    ])

    for family in reading_families:
        if (OUTPUT_DIR / f'{family}.png').exists():
            lines.append(f'| {family} | ![Preview of {family}](images/sd-font-previews/{family}.png) |')
        else:
            lines.append(f'| {family} | (no preview image yet) |')

    return '\n'.join(lines) + '\n'


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '--only-missing',
        action='store_true',
        help='Only render preview images that do not already exist.',
    )
    parser.add_argument(
        '--family',
        action='append',
        dest='families',
        help='Render only the specified family (repeatable).',
    )
    args = parser.parse_args()

    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)

    with YAML_PATH.open('r', encoding='utf-8') as yaml_file:
        manifest = yaml.safe_load(yaml_file)

    family_map = {family['name']: family for family in manifest['families']}
    all_dirs = [p.name for p in sorted(ROOT.iterdir()) if p.is_dir()]
    reading_families = sorted(
        (
            name
            for name in all_dirs
            if family_map.get(name, {}).get('format') not in NON_READING_FORMATS
        ),
        key=str.lower,
    )

    targets = reading_families
    if args.families:
        requested = set(args.families)
        unknown = sorted(requested - set(reading_families))
        if unknown:
            print(f'Unknown reading font families: {", ".join(unknown)}', file=sys.stderr)
            return 1
        targets = [name for name in reading_families if name in requested]

    if not features.check('raqm'):
        print(
            'Warning: Pillow built without libraqm; complex scripts (Indic/Arabic/Hebrew/Myanmar) '
            'will not be shaped properly.',
            file=sys.stderr,
        )

    rendered = 0
    for family in targets:
        output_file = OUTPUT_DIR / f'{family}.png'
        if args.only_missing and output_file.exists():
            continue

        font_path = resolve_font_path(family, family_map)
        if font_path is None:
            print(f'Error: no source font found for {family}', file=sys.stderr)
            return 1

        sample_text, direction, language = sample_for_family(family, family_map.get(family))
        missing = check_glyph_coverage(font_path, f'{family} - {sample_text}')
        if missing:
            print(
                f'Error: font {font_path} is missing glyphs for {family}: {missing!r}',
                file=sys.stderr,
            )
            return 1

        render_preview(family, font_path, sample_text, direction, language, output_file)
        rendered += 1

    MD_PATH.write_text(build_markdown(reading_families, family_map, all_dirs), encoding='utf-8')
    print(f'Rendered {rendered} preview images and updated {MD_PATH} ({len(reading_families)} families).')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
