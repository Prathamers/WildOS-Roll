"""Where Wild OS speech keeps its files, what it downloads and which voices it offers."""

import json
import os

DATA = os.environ.get('WILDOS_SPEECH_DATA', '/var/lib/wildos-speech')
LIB = os.path.dirname(os.path.abspath(__file__))

# Microsoft's own build of ONNX Runtime: Debian's runs Kokoro about four
# times slower. Only the Python binding is kept, which carries the whole
# runtime; it is built for Python 3.14, forky's Python.
ORT_VERSION = '1.32.0'
ORT_DIR = os.path.join(DATA, 'onnxruntime-' + ORT_VERSION)
MODEL = os.path.join(DATA, 'kokoro-v1.0.int8.onnx')
VOICES = os.path.join(DATA, 'voices-v1.0.bin')
VOCAB = os.path.join(LIB, 'vocab.json')

DOWNLOADS = [
    {
        'name': 'onnxruntime-1.32.0-cp314-cp314-manylinux_2_28_x86_64.whl',
        'url': 'https://files.pythonhosted.org/packages/94/b5/cd55e7f1dfcf2e5fbf3a6915a8c6b4cf81df091e81de2db40e58357ffba4/onnxruntime-1.32.0-cp314-cp314-manylinux_2_28_x86_64.whl',
        'sha256': '48b878f9551d465aa79ee94ecaf49a1f6b5d27f2975efa775ded374db14d0af1',
        'size': 27780528,
        'unpack': ORT_DIR,
    },
    {
        'name': 'kokoro-v1.0.int8.onnx',
        'url': 'https://github.com/thewh1teagle/kokoro-onnx/releases/download/model-files-v1.0/kokoro-v1.0.int8.onnx',
        'sha256': '6e742170d309016e5891a994e1ce1559c702a2ccd0075e67ef7157974f6406cb',
        'size': 92361271,
        'path': MODEL,
    },
    {
        'name': 'voices-v1.0.bin',
        'url': 'https://github.com/thewh1teagle/kokoro-onnx/releases/download/model-files-v1.0/voices-v1.0.bin',
        'sha256': 'bca610b8308e8d99f32e6fe4197e7ec01679264efed0cac9140fe9c29f1fbf7d',
        'size': 28214398,
        'path': VOICES,
    },
]

# Written last by speech-fetch, so its presence means every file is in place.
READY = os.path.join(DATA, 'ready-' + ORT_VERSION)

# Name shown to apps, Kokoro voice, language, gender. The language is also
# the eSpeak NG voice that turns text into phonemes for it, which is what
# Kokoro was trained on for every language here. British first: Wild OS's
# default English is en-GB. Names are unique, as apps pick voices by name;
# a name Kokoro uses in two languages gets the country after it.
# Japanese and Mandarin are in the voice file too but are left out: Kokoro
# learnt them from misaki's own phonemes (pyopenjtalk, and jieba with
# pypinyin), which eSpeak's do not match.
VOICE_TABLE = [
    ('Emma', 'bf_emma', 'en-GB', 'female'),
    ('Isabella', 'bf_isabella', 'en-GB', 'female'),
    ('Alice', 'bf_alice', 'en-GB', 'female'),
    ('Lily', 'bf_lily', 'en-GB', 'female'),
    ('George', 'bm_george', 'en-GB', 'male'),
    ('Fable', 'bm_fable', 'en-GB', 'male'),
    ('Lewis', 'bm_lewis', 'en-GB', 'male'),
    ('Daniel', 'bm_daniel', 'en-GB', 'male'),
    ('Heart', 'af_heart', 'en-US', 'female'),
    ('Bella', 'af_bella', 'en-US', 'female'),
    ('Nicole', 'af_nicole', 'en-US', 'female'),
    ('Sarah', 'af_sarah', 'en-US', 'female'),
    ('Nova', 'af_nova', 'en-US', 'female'),
    ('Sky', 'af_sky', 'en-US', 'female'),
    ('Alloy', 'af_alloy', 'en-US', 'female'),
    ('Aoede', 'af_aoede', 'en-US', 'female'),
    ('Jessica', 'af_jessica', 'en-US', 'female'),
    ('Kore', 'af_kore', 'en-US', 'female'),
    ('River', 'af_river', 'en-US', 'female'),
    ('Michael', 'am_michael', 'en-US', 'male'),
    ('Fenrir', 'am_fenrir', 'en-US', 'male'),
    ('Puck', 'am_puck', 'en-US', 'male'),
    ('Adam', 'am_adam', 'en-US', 'male'),
    ('Echo', 'am_echo', 'en-US', 'male'),
    ('Eric', 'am_eric', 'en-US', 'male'),
    ('Liam', 'am_liam', 'en-US', 'male'),
    ('Onyx', 'am_onyx', 'en-US', 'male'),
    ('Santa', 'am_santa', 'en-US', 'male'),
    ('Sara', 'if_sara', 'it', 'female'),
    ('Nicola', 'im_nicola', 'it', 'male'),
    ('Dora', 'ef_dora', 'es', 'female'),
    ('Alex', 'em_alex', 'es', 'male'),
    ('Santa (España)', 'em_santa', 'es', 'male'),
    ('Siwis', 'ff_siwis', 'fr-FR', 'female'),
    ('Alpha', 'hf_alpha', 'hi', 'female'),
    ('Beta', 'hf_beta', 'hi', 'female'),
    ('Omega', 'hm_omega', 'hi', 'male'),
    ('Psi', 'hm_psi', 'hi', 'male'),
    ('Dora (Brasil)', 'pf_dora', 'pt-BR', 'female'),
    ('Alex (Brasil)', 'pm_alex', 'pt-BR', 'male'),
    ('Santa (Brasil)', 'pm_santa', 'pt-BR', 'male'),
]

# The voice an app hears when it names none, by its language and the voice
# type it asks for (Speech Dispatcher's own default is MALE1). A language
# with no voice of that type uses its other one.
DEFAULTS = {
    ('en-GB', 'female'): 'Emma',
    ('en-GB', 'male'): 'George',
    ('en-US', 'female'): 'Heart',
    ('en-US', 'male'): 'Michael',
    ('it', 'female'): 'Sara',
    ('it', 'male'): 'Nicola',
    ('es', 'female'): 'Dora',
    ('es', 'male'): 'Alex',
    ('fr', 'female'): 'Siwis',
    ('hi', 'female'): 'Alpha',
    ('hi', 'male'): 'Omega',
    ('pt-br', 'female'): 'Dora (Brasil)',
    ('pt-br', 'male'): 'Alex (Brasil)',
}

# Languages Settings offers eSpeak NG's own voices for: those Wild OS is
# translated into that Kokoro does not speak. Portugal's Portuguese stays
# here rather than with the Brazilian voices, whose accent and spelling
# rules are Brazil's.
ESPEAK_LANGUAGES = ['ar', 'bg', 'bn', 'ca', 'cs', 'da', 'de', 'el', 'et', 'fi', 'hr', 'hu', 'id', 'ja', 'ko',
                    'lt', 'lv', 'mr', 'ms', 'nb', 'nl', 'pl', 'pt', 'ro', 'ru', 'sk', 'sl', 'sr', 'sv', 'ta',
                    'te', 'th', 'tr', 'uk', 'vi', 'zh']
ESPEAK_TYPES = [('MALE1', 'male'), ('FEMALE1', 'female')]

# What Settings > Accessibility > Voice plays, in each language's own words
# whatever language Settings is in.
SAMPLES = {
    'en': 'Hello, this is how I sound when I read to you.',
    'it': 'Ciao, ecco come suono quando ti leggo qualcosa.',
    'es': 'Hola, así sueno cuando te leo en voz alta.',
    'fr': 'Bonjour, voici ma voix quand je vous fais la lecture.',
    'hi': 'नमस्ते, पढ़कर सुनाते समय मेरी आवाज़ ऐसी लगती है।',
    'pt-br': 'Olá, é assim que eu soo quando leio para você.',
    'ar': 'مرحباً، هكذا يبدو صوتي عندما أقرأ لك.',
    'bg': 'Здравейте, ето как звучи гласът ми, когато ви чета.',
    'bn': 'নমস্কার, আমি যখন আপনাকে পড়ে শোনাই, তখন আমার কণ্ঠ এমন শোনায়।',
    'ca': 'Hola, així sono quan et llegeixo.',
    'cs': 'Dobrý den, takhle zním, když vám předčítám.',
    'da': 'Hej, sådan lyder jeg, når jeg læser op for dig.',
    'de': 'Hallo, so klinge ich, wenn ich dir vorlese.',
    'el': 'Γεια σας, έτσι ακούγομαι όταν σας διαβάζω.',
    'et': 'Tere, nii kõlan ma, kui sulle ette loen.',
    'fi': 'Hei, tältä kuulostan, kun luen sinulle ääneen.',
    'hr': 'Pozdrav, ovako zvučim kad vam čitam.',
    'hu': 'Szia, így szólok, amikor felolvasok neked.',
    'id': 'Halo, beginilah suara saya saat membacakan untuk Anda.',
    'ja': 'こんにちは。読み上げるときは、こんな声です。',
    'ko': '안녕하세요. 읽어 드릴 때 제 목소리는 이렇습니다.',
    'lt': 'Sveiki, taip skamba mano balsas, kai jums skaitau.',
    'lv': 'Sveiki, tā skan mana balss, kad es jums lasu.',
    'mr': 'नमस्कार, मी तुम्हाला वाचून दाखवताना माझा आवाज असा ऐकू येतो.',
    'ms': 'Helo, beginilah bunyi suara saya apabila membaca untuk anda.',
    'nb': 'Hei, slik høres jeg ut når jeg leser høyt for deg.',
    'nl': 'Hallo, zo klink ik als ik je voorlees.',
    'pl': 'Dzień dobry, tak brzmi mój głos, gdy czytam na głos.',
    'pt': 'Olá, é assim que soo quando leio para si.',
    'ro': 'Bună, așa sună vocea mea când vă citesc.',
    'ru': 'Здравствуйте, вот так звучит мой голос, когда я читаю вам вслух.',
    'sk': 'Dobrý deň, takto znie môj hlas, keď vám čítam.',
    'sl': 'Pozdravljeni, tako zvenim, ko vam berem.',
    'sr': 'Здраво, овако звучим када вам читам.',
    'sv': 'Hej, så här låter jag när jag läser upp för dig.',
    'ta': 'வணக்கம், நான் உங்களுக்குப் படித்துக் காட்டும்போது என் குரல் இப்படி ஒலிக்கும்.',
    'te': 'నమస్కారం, నేను మీకు చదివి వినిపించేటప్పుడు నా స్వరం ఇలా ఉంటుంది.',
    'th': 'สวัสดี นี่คือเสียงของฉันเวลาอ่านให้คุณฟัง',
    'tr': 'Merhaba, size okurken sesim böyle duyulur.',
    'uk': 'Вітаю, ось так звучить мій голос, коли я читаю вам уголос.',
    'vi': 'Xin chào, đây là giọng của tôi khi đọc cho bạn nghe.',
    'zh': '你好，这是我为你朗读时的声音。',
}


def group(language):
    """The language a voice choice is kept for: Brazilian Portuguese apart
    from Portugal's, every other language by its main code."""
    lang = (language or '').lower().replace('_', '-')
    if lang.startswith('pt-br'):
        return 'pt-br'
    return lang.split('-')[0]


def title(name):
    """The name without the country added to keep it unique."""
    return name.split(' (')[0]


def ready():
    return os.path.exists(READY)


def choice_path():
    config = os.environ.get('XDG_CONFIG_HOME') or os.path.join(os.path.expanduser('~'), '.config')
    return os.path.join(config, 'wildos', 'speech.json')


def user_choice():
    """The voice per language and the speed picked in Settings, as
    {'voices': {'en': 'George'}, 'rate': 20}. Read for every message, so a
    change applies to the next thing said without restarting anything."""
    try:
        with open(choice_path(), encoding='utf-8') as f:
            data = json.load(f)
    except (OSError, ValueError):
        return {'voices': {}, 'rate': 0}
    voices = data.get('voices') if isinstance(data, dict) and isinstance(data.get('voices'), dict) else {}
    voices = {k: v for k, v in voices.items() if isinstance(v, str)}
    try:
        rate = max(-100, min(100, int(data.get('rate', 0))))
    except (AttributeError, TypeError, ValueError):
        rate = 0
    return {'voices': voices, 'rate': rate}
