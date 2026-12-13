// Outbreak: a zombie-style Survival mode, inspired by the MW2 mod AI Zombies eXtreme but written from scratch.
// Enemies never shoot, they run at you and hit you. You start with a pistol and 500, earn money for every hit,
// and spend it on a weapon box, ammo and two perks. Kills sometimes drop a pickup.
// The three stations stand on Dome's armoury crates. Rounds are in rounds.csv.

init()
{
    precachemodel( "com_plasticcase_green_big" );
    precacheitem( "iw5_usp45_mp" );
    precacheitem( "iw5_p99_mp" );
    precacheitem( "iw5_m9_mp" );
    precacheitem( "iw5_44magnum_mp" );
    precacheitem( "iw5_deserteagle_mp" );

    level.ncp_round = 0;
    level.ncp_frozen = 0;
    level.ncp_double = 0;
    level.ncp_box = box_weapons();

    for ( i = 0; i < level.ncp_box.size; i++ )
        precacheitem( level.ncp_box[i] );

    thread rounds();
    thread infect_new();
    thread players();
    thread hud();
    thread stations();
}

box_weapons()
{
    names = "ak47 m4 acr g36c scar mk14 cm901 type95 m16 fad mp5 mp7 ump45 p90 pp90m1 spas12 striker aa12 usas12 ksg 1887 m60 mk46 pecheneg mg36 sa80 msr barrett dragunov rsass as50 l96a1 fmg9 g18 skorpion mp9";
    list = strtok( names, " " );

    for ( i = 0; i < list.size; i++ )
        list[i] = "iw5_" + list[i] + "_mp";

    return list;
}

rounds()
{
    for (;;)
    {
        level waittill( "wave_started", number );

        if ( isdefined( number ) )
            level.ncp_round = number;
        else
            level.ncp_round++;

        if ( level.ncp_round % 5 == 0 )
            iprintlnbold( "Round " + level.ncp_round + ": runners" );
        else
            iprintlnbold( "Round " + level.ncp_round );
    }
}

// ---- players --------------------------------------------------------------------------------------------------

players()
{
    wait 4;
    iprintlnbold( "OUTBREAK" );

    for ( i = 0; i < level.players.size; i++ )
        level.players[i] thread start_kit();
}

start_kit()
{
    self endon( "death" );
    pistols = strtok( "iw5_usp45_mp iw5_p99_mp iw5_m9_mp iw5_44magnum_mp iw5_deserteagle_mp", " " );
    pistol = pistols[randomint( pistols.size )];
    self takeallweapons();
    self giveweapon( pistol );
    self givemaxammo( pistol );
    self giveweapon( "fraggrenade" );
    self switchtoweapon( pistol );
    set_money( 500 );
}

set_money( amount )
{
    if ( !isdefined( self._id_3ED7 ) )
        return;

    self._id_3ED7 = amount;
    self notify( "credit_updated" );
}

pay( amount )
{
    if ( !isdefined( self._id_3ED7 ) || self._id_3ED7 < amount )
        return 0;

    set_money( self._id_3ED7 - amount );
    return 1;
}

earn( amount )
{
    if ( !isdefined( self._id_3ED7 ) )
        return;

    if ( level.ncp_double )
        amount *= 2;

    set_money( self._id_3ED7 + amount );
}

// ---- zombies --------------------------------------------------------------------------------------------------

infect_new()
{
    for (;;)
    {
        enemies = getaiarray( "axis" );

        for ( i = 0; i < enemies.size; i++ )
        {
            if ( isdefined( enemies[i].ncp_infected ) )
                continue;

            enemies[i].ncp_infected = 1;
            enemies[i] thread hit_money();
            enemies[i] thread drop_on_death();

            // hounds already hunt in melee
            if ( !isdefined( enemies[i].type ) || enemies[i].type != "dog" )
                enemies[i] thread infect();
        }

        wait 0.2;
    }
}

infect()
{
    self endon( "death" );
    round = level.ncp_round;

    if ( round > 20 )
        round = 20;

    rate = 0.9 + round * 0.02;

    if ( level.ncp_round % 5 == 0 )
        rate = 1.35;

    self.health = int( self.health * ( 1 + round * 0.08 ) );
    thread strike();

    // the Survival scripts reset these as they run, so they are put back every half second
    for (;;)
    {
        self.ignoreall = 1;
        self.ignoresuppression = 1;
        self.grenadeammo = 0;
        self.disableexits = 1;
        self.disablearrivals = 1;
        self.combatmode = "no_cover";
        self.goalradius = 32;
        self.moveplaybackrate = rate;
        prey = nearest_player( self.origin );

        if ( level.ncp_frozen )
            self setgoalpos( self.origin );
        else if ( isdefined( prey ) )
            self setgoalpos( prey.origin );

        wait 0.5;
    }
}

strike()
{
    self endon( "death" );

    for (;;)
    {
        wait 0.1;

        if ( level.ncp_frozen )
            continue;

        prey = nearest_player( self.origin );

        if ( !isdefined( prey ) || distance( self.origin, prey.origin ) > 60 )
            continue;

        wait 0.15;

        if ( isalive( prey ) && distance( self.origin, prey.origin ) <= 70 )
            prey dodamage( 45, self.origin, self );

        wait 1;
    }
}

nearest_player( from )
{
    best = undefined;
    best_distance = 0;

    for ( i = 0; i < level.players.size; i++ )
    {
        player = level.players[i];

        if ( !isalive( player ) )
            continue;

        away = distancesquared( from, player.origin );

        if ( !isdefined( best ) || away < best_distance )
        {
            best = player;
            best_distance = away;
        }
    }

    return best;
}

hit_money()
{
    self endon( "death" );

    for (;;)
    {
        self waittill( "damage", amount, attacker );

        if ( isdefined( attacker ) && isplayer( attacker ) )
            attacker earn( 5 );
    }
}

// ---- pickups --------------------------------------------------------------------------------------------------

drop_on_death()
{
    self waittill( "death" );

    if ( !isdefined( self ) || randomint( 25 ) != 0 )
        return;

    kinds = strtok( "ammo nuke double freeze", " " );
    level thread pickup( self.origin + ( 0, 0, 30 ), kinds[randomint( kinds.size )] );
}

pickup( at, kind )
{
    crate = spawn( "script_model", at );
    crate setmodel( "com_plasticcase_green_big" );

    for ( time = 0; time < 200; time++ )
    {
        crate.angles += ( 0, 9, 0 );
        player = nearest_player( at );

        if ( isdefined( player ) && distance( at, player.origin ) < 75 )
        {
            player thread reward( kind );
            break;
        }

        wait 0.1;
    }

    crate delete();
}

reward( kind )
{
    if ( kind == "ammo" )
    {
        iprintlnbold( "Max ammo" );

        for ( i = 0; i < level.players.size; i++ )
            level.players[i] refill();
    }
    else if ( kind == "nuke" )
    {
        iprintlnbold( "Nuke" );
        enemies = getaiarray( "axis" );

        for ( i = 0; i < enemies.size; i++ )
            enemies[i] dodamage( enemies[i].health + 100, enemies[i].origin );

        for ( i = 0; i < level.players.size; i++ )
            level.players[i] earn( 400 );
    }
    else if ( kind == "double" )
    {
        iprintlnbold( "Double money, 30 seconds" );
        level notify( "ncp_double" );
        level endon( "ncp_double" );
        level.ncp_double = 1;
        wait 30;
        level.ncp_double = 0;
    }
    else
    {
        iprintlnbold( "Freeze" );
        level notify( "ncp_freeze" );
        level endon( "ncp_freeze" );
        level.ncp_frozen = 1;
        wait 12;
        level.ncp_frozen = 0;
    }
}

refill()
{
    weapons = self getweaponslistall();

    for ( i = 0; i < weapons.size; i++ )
        self givemaxammo( weapons[i] );
}

// ---- stations -------------------------------------------------------------------------------------------------

stations()
{
    wait 4;

    for ( i = 0; i < level.players.size; i++ )
        level.players[i] thread shop();
}

shop()
{
    level endon( "special_op_terminated" );
    hint = text( "center", "middle", 0, 70, 1.5 );
    box = ( 39, -369, -375 );
    ammo = ( -1480, 1088, -413 );
    perks = ( 436, 2512, -240 );

    for (;;)
    {
        wait 0.1;
        station = "";

        if ( distance( self.origin, box ) < 110 )
        {
            station = "box";
            hint settext( "Hold use: weapon box (950)" );
        }
        else if ( distance( self.origin, ammo ) < 110 )
        {
            station = "ammo";
            hint settext( "Hold use: full ammo (750)" );
        }
        else if ( distance( self.origin, perks ) < 110 )
        {
            station = "perks";

            if ( !isdefined( self.ncp_tough ) )
                hint settext( "Hold use: toughness (2500)" );
            else
                hint settext( "Hold use: fast reload (3000)" );
        }

        hint.alpha = station != "";

        if ( station == "" || !self usebuttonpressed() )
            continue;

        wait 0.4;

        if ( !self usebuttonpressed() )
            continue;

        buy( station );

        while ( self usebuttonpressed() )
            wait 0.1;
    }
}

buy( station )
{
    if ( station == "box" )
    {
        if ( !pay( 950 ) )
            return;

        weapon = level.ncp_box[randomint( level.ncp_box.size )];
        current = self getcurrentweapon();

        if ( self getweaponslistprimaries().size >= 2 && current != "none" )
            self takeweapon( current );

        self giveweapon( weapon );
        self givemaxammo( weapon );
        self switchtoweapon( weapon );
    }
    else if ( station == "ammo" )
    {
        if ( pay( 750 ) )
            refill();
    }
    else if ( !isdefined( self.ncp_tough ) )
    {
        if ( !pay( 2500 ) )
            return;

        self.ncp_tough = 1;
        self.maxhealth = self.maxhealth * 2;
        self.health = self.maxhealth;
        self iprintlnbold( "Toughness" );
    }
    else if ( !isdefined( self.ncp_reload ) )
    {
        if ( !pay( 3000 ) )
            return;

        self.ncp_reload = 1;
        self setperk( "specialty_fastreload", 1, 0 );
        self iprintlnbold( "Fast reload" );
    }
}

// ---- HUD ------------------------------------------------------------------------------------------------------

text( align_x, align_y, x, y, scale )
{
    element = newclienthudelem( self );
    element.horzalign = align_x;
    element.vertalign = align_y;
    element.alignx = align_x;
    element.aligny = align_y;
    element.x = x;
    element.y = y;
    element.fontscale = scale;
    element.alpha = 0;
    return element;
}

hud()
{
    wait 4;
    counter = newhudelem();
    counter.horzalign = "left";
    counter.vertalign = "top";
    counter.x = 8;
    counter.y = 70;
    counter.fontscale = 1.6;
    counter.color = ( 0.9, 0.3, 0.2 );
    counter.label = &"Zombies: ";

    for (;;)
    {
        counter setvalue( getaiarray( "axis" ).size );
        wait 0.5;
    }
}
