// Outbreak: a Survival mode where the enemy does not shoot. They come for you, more of them and faster each round.
// Money, armouries, air support and co-op work as in Survival. Rounds are set in rounds.csv.

init()
{
    level.ncp_round = 0;
    thread rounds();
    thread infect_new();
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

        iprintlnbold( "Round " + level.ncp_round );
    }
}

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
            enemies[i] thread infect();
        }

        wait 0.25;
    }
}

infect()
{
    self endon( "death" );

    // hounds already behave the way we want
    if ( isdefined( self.type ) && self.type == "dog" )
        return;

    self.dontevershoot = 1;
    self.grenadeammo = 0;
    self.combatmode = "no_cover";
    self.ignoresuppression = 1;
    self.disablebulletwhizbyreaction = 1;
    self.disableexits = 1;
    self.disablearrivals = 1;
    self.goalradius = 64;
    self.pathenemyfightdist = 64;

    steps = level.ncp_round;

    if ( steps > 20 )
        steps = 20;

    // shamblers early, sprinters late, and tougher every round
    self.moveplaybackrate = 0.85 + steps * 0.02;
    self.health = int( self.health * ( 1 + steps * 0.08 ) );

    for (;;)
    {
        prey = nearest_player();

        if ( isdefined( prey ) )
            self setgoalentity( prey );

        wait 1;
    }
}

nearest_player()
{
    best = undefined;
    best_distance = 0;

    for ( i = 0; i < level.players.size; i++ )
    {
        player = level.players[i];

        if ( !isalive( player ) )
            continue;

        away = distancesquared( self.origin, player.origin );

        if ( !isdefined( best ) || away < best_distance )
        {
            best = player;
            best_distance = away;
        }
    }

    return best;
}
