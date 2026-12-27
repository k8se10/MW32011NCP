-- VI Emotes: emote catalog (scripts/lib/vi_emotes_list.luau)
--
-- Edit this file to add, remove or rename emotes. VISE reloads the mod when you save.
-- Each emote is one of:
--   { label = "Name", scenario = "stand_dance_rock_high", hash = 0x7801796B }
--       a GTA VI scenario played in place (hash optional: without it the name is hashed
--       with vise.joaat). The names come from VISE's verified 1.0.2.1 scenario catalog.
--   { label = "Name", anim = { dict = "dict_name", clip = "clip_name" }, loop = true }
--       an animation clip (experimental): played with TASK::PLAY_ENTITY_SCRIPTED_ANIM.
--       Use it for clips you know exist in the game, or that you added with vise-vfs.
--       dict and clip may also be "0xHASH" strings.
-- party = true on a category (or on one emote) makes nearby people join in when Party mode is on.

return {
    {
        id = "hiphop",
        label = "Balli Hip-Hop",
        party = true,
        emotes = {
            { label = "Hip-Hop Carico", scenario = "stand_dance_hiphop_high", hash = 0xA9227024 },
            { label = "Hip-Hop", scenario = "stand_dance_hiphop_med", hash = 0x2D4B22B4 },
            { label = "Hip-Hop Tranquillo", scenario = "stand_dance_hiphop_low", hash = 0x24B4D1A8 },
            { label = "Hip-Hop Sexy Max", scenario = "stand_dance_hiphop_sexy_max", hash = 0x1A94DC17 },
            { label = "Hip-Hop Sexy", scenario = "stand_dance_hiphop_sexy_high", hash = 0xCB4A4E11 },
            { label = "Hip-Hop Sexy Soft", scenario = "stand_dance_hiphop_sexy_med", hash = 0x332BA4D4 },
            { label = "Hip-Hop Sexy Lento", scenario = "stand_dance_hiphop_sexy_low", hash = 0x07A03705 },
            { label = "Hip-Hop Imbarazzante", scenario = "stand_dance_hiphop_cringe_med", hash = 0xEC6DDEF7 },
        },
    },
    {
        id = "techno",
        label = "Balli Techno",
        party = true,
        emotes = {
            { label = "Techno Max", scenario = "stand_dance_techno_max", hash = 0xFC243571 },
            { label = "Techno Carico", scenario = "stand_dance_techno_high", hash = 0xAF92DD46 },
            { label = "Techno", scenario = "stand_dance_techno_med", hash = 0x7785B0CE },
            { label = "Techno Tranquillo", scenario = "stand_dance_techno_low", hash = 0x431C74E2 },
            { label = "Mani al Cielo Max", scenario = "stand_dance_techno_handsinair_max", hash = 0x456735B1 },
            { label = "Mani al Cielo", scenario = "stand_dance_techno_handsinair_high", hash = 0xC3ED327F },
            { label = "Mani al Cielo Soft", scenario = "stand_dance_techno_handsinair_med", hash = 0xB99AA242 },
            { label = "Mani al Cielo Lento", scenario = "stand_dance_techno_handsinair_low", hash = 0xBC467459 },
            { label = "Techno Sexy Max", scenario = "stand_dance_techno_sexy_max", hash = 0xD447AFE4 },
            { label = "Techno Sexy", scenario = "stand_dance_techno_sexy_high", hash = 0xEB184842 },
            { label = "Techno Sexy Soft", scenario = "stand_dance_techno_sexy_med", hash = 0x84B11560 },
            { label = "Techno Sexy Lento", scenario = "stand_dance_techno_sexy_low", hash = 0x05FC4868 },
            { label = "Techno Imbarazzante Max", scenario = "stand_dance_techno_cringe_max", hash = 0x554C8154 },
            { label = "Techno Imbarazzante", scenario = "stand_dance_techno_cringe_high", hash = 0x92372543 },
            { label = "Techno Goffo", scenario = "stand_dance_techno_cringe_med", hash = 0x9C030B20 },
        },
    },
    {
        id = "rock",
        label = "Balli Rock",
        party = true,
        emotes = {
            { label = "Rock Max", scenario = "stand_dance_rock_max", hash = 0x2FA1F412 },
            { label = "Rock Carico", scenario = "stand_dance_rock_high", hash = 0x7801796B },
            { label = "Rock", scenario = "stand_dance_rock_med", hash = 0x6BDDE801 },
            { label = "Rock Tranquillo", scenario = "stand_dance_rock_low", hash = 0x34958448 },
            { label = "Rock Sexy Max", scenario = "stand_dance_rock_sexy_max", hash = 0xEF048FFD },
            { label = "Rock Sexy", scenario = "stand_dance_rock_sexy_high", hash = 0xD5B73992 },
            { label = "Rock Sexy Soft", scenario = "stand_dance_rock_sexy_med", hash = 0x777E1C7E },
            { label = "Rock Sexy Lento", scenario = "stand_dance_rock_sexy_low", hash = 0x183B34EE },
        },
    },
    {
        id = "latin",
        label = "Balli Latino & Twerk",
        party = true,
        emotes = {
            { label = "Latino Carico", scenario = "stand_dance_latin_high", hash = 0xC8C29E86 },
            { label = "Latino", scenario = "stand_dance_latin_med", hash = 0x562CB17D },
            { label = "Latino Tranquillo", scenario = "stand_dance_latin_low", hash = 0x77B9DB1C },
            { label = "Latino Sexy", scenario = "stand_dance_latin_sexy_high", hash = 0x1A2F6C3C },
            { label = "Latino Sexy Lento", scenario = "stand_dance_latin_sexy_low", hash = 0xC698A304 },
            { label = "Latino Mani al Cielo", scenario = "stand_dance_latin_sexy_handsinair_high", hash = 0x53C30AFB },
            { label = "Twerk", scenario = "stand_dance_twerk", hash = 0xF9532E23 },
            { label = "Twerk sul Palco", scenario = "lean_stage_dance_twerk", hash = 0xBEB35F78 },
            { label = "Ballo da Ubriaco", scenario = "stand_dance_drunk_med", hash = 0x49BEC0A6 },
            { label = "Ballerina in Attesa", scenario = "stand_dance_sexy_waiting_dancer", hash = 0x2C16D55C },
        },
    },
    {
        id = "gesti",
        label = "Gesti & Celebrazioni",
        party = false,
        emotes = {
            { label = "Esulta", scenario = "stand_cheer", hash = 0x739EC644 },
            { label = "Civettuolo", scenario = "stand_flirty", hash = 0x08F52994 },
            { label = "Braccia Incrociate", scenario = "stand_armscrossed", hash = 0x240964F6 },
            { label = "Braccia Incrociate Gang", scenario = "stand_armscrossed_gangvibe", hash = 0x209CE39D },
            { label = "Posa Gang", scenario = "stand_generic_gangvibe", hash = 0x5C7082E0 },
            { label = "Stressato", scenario = "stand_stressed", hash = 0x151CCB19 },
            { label = "Esausto", scenario = "stand_exhausted", hash = 0xCFC20DF1 },
            { label = "Nausea", scenario = "stand_ill", hash = 0xCEAEE720 },
            { label = "Agitato", scenario = "stand_tweak", hash = 0x5FD414D0 },
            { label = "Attesa", scenario = "stand_wait", hash = 0xC6315488 },
            { label = "Scatta una Foto", scenario = "stand_camera_takephoto", hash = 0x7A36875A },
            { label = "Selfie allo Specchio", scenario = "stand_mirror_selfie", hash = 0x4902EAC8 },
            { label = "Crema Solare", scenario = "stand_applysuntanlotion", hash = 0x663E823F },
            { label = "Mangia", scenario = "stand_eat_handheldfood", hash = 0xA399EA23 },
            { label = "Frullato Proteico", scenario = "stand_proteinshake", hash = 0x9D696A5A },
            { label = "Vomita", scenario = "kneel_vomit_drunk", hash = 0x658FA5E4 },
        },
    },
    {
        id = "fitness",
        label = "Fitness",
        party = false,
        emotes = {
            { label = "Stretching", scenario = "stand_stretch", hash = 0x65591ABB },
            { label = "Stretching Braccia", scenario = "stand_stretch_arms", hash = 0xD9FB3C93 },
            { label = "Squat", scenario = "stand_squats", hash = 0x72CD03E6 },
            { label = "Burpee", scenario = "stand_burpee", hash = 0x281E9F1E },
            { label = "Flessioni", scenario = "kneel_pushups_ground", hash = 0x3C488CD6 },
            { label = "Addominali", scenario = "lying_ground_situps", hash = 0x30CF8238 },
            { label = "Plank", scenario = "lying_plank", hash = 0x79245B1C },
            { label = "Crunch Bicicletta", scenario = "lying_ground_bicyclecrunches", hash = 0xCA0D442A },
            { label = "Hip Thrust", scenario = "lying_ground_hipthrusts", hash = 0x3E3AA593 },
            { label = "Alzate Laterali", scenario = "stand_lateralraises", hash = 0x71B2E70E },
            { label = "Yoga", scenario = "sit_ground_yoga", hash = 0xEF7C9ECA },
            { label = "Meditazione", scenario = "sit_ground_meditate", hash = 0x49A7A885 },
        },
    },
    {
        id = "relax",
        label = "Relax",
        party = false,
        emotes = {
            { label = "Siediti a Terra", scenario = "sit_ground", hash = 0x74A70E3A },
            { label = "Annoiato", scenario = "sit_ground_bored", hash = 0x1C9DE9F9 },
            { label = "Depresso", scenario = "sit_ground_depressed", hash = 0xA7F95286 },
            { label = "Sdraiati", scenario = "lying_ground_onback", hash = 0xC244946D },
            { label = "Abbronzatura", scenario = "lying_ground_sunbathe_faceup", hash = 0xB8843E57 },
            { label = "Abbronzatura Prono", scenario = "lying_ground_sunbathe_facedown", hash = 0xE2BCA31D },
            { label = "Svenuto", scenario = "lying_ground_passedout", hash = 0x25ABA0AF },
        },
    },
}
