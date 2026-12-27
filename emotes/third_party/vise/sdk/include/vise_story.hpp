#pragma once

#include <array>
#include <charconv>
#include <cstdint>
#include <string_view>

namespace vise::story {

inline constexpr uint64_t flow_run_hash = 0x5649534553544F01ull;
inline constexpr uint64_t mission_active_hash = 0x5649534553544F02ull;
inline constexpr uint64_t flow_status_hash = 0x5649534553544F03ull;
inline constexpr uint64_t save_write_count_hash = 0x5649534553544F04ull;

enum class FlowStatus : int32_t {
    idle, queued, running, completed, blocked, unavailable, faulted,
};

constexpr const char* status_name(FlowStatus status) noexcept
{
    switch (status) {
    case FlowStatus::idle: return "idle";
    case FlowStatus::queued: return "queued";
    case FlowStatus::running: return "running";
    case FlowStatus::completed: return "completed";
    case FlowStatus::blocked: return "blocked";
    case FlowStatus::unavailable: return "unavailable";
    case FlowStatus::faulted: return "faulted";
    }
    return "unavailable";
}

enum class Category : uint8_t { Story, Contact, Character, Task };
constexpr const char* category_name(Category category) noexcept
{
    switch (category) {
    case Category::Story: return "Story";
    case Category::Contact: return "Contact";
    case Category::Character: return "Character";
    case Category::Task: return "Task";
    }
    return "";
}

struct Mission {
    uint32_t node;
    const char* title;
    const char* id;
    Category category;
    uint8_t chapter;
    bool self_start;
};

// Xbox Series 1.0.2.1 flow targets in story order. An empty title preserves the node
// for hash lookup. These IDs are flow nodes, distinct from script and stage hashes.
// Data from ViceHook v0.9.1 menu/storylist.h (MIT, see docs/licenses/vicehook.txt).
inline constexpr std::array<Mission, 266> missions{{
    {0x5C26B547u, "Prologue", "int_cred", Category::Story, 1, true},
    {0x92396B93u, "Prologue", "int_prolo", Category::Story, 1, true},
    {0x8584206Eu, "Gone Fishing", "int_chase", Category::Story, 1, true},
    {0xCA9FE4B1u, "", "", Category::Character, 1, true},
    {0xCB438CFAu, "", "", Category::Character, 1, false},
    {0xC52336CAu, "Bring Out the Chimp", "", Category::Character, 1, false},
    {0x941FF956u, "Gear Up", "", Category::Task, 1, false},
    {0x420D4E5Fu, "", "", Category::Character, 1, false},
    {0x2E52C93Fu, "VC Oceanarium", "", Category::Character, 1, false},
    {0x390EC5B1u, "", "", Category::Character, 1, false},
    {0x0B8F732Bu, "The Final Flush", "", Category::Character, 1, true},
    {0x1F918674u, "Just a Scratch", "", Category::Task, 1, false},
    {0xD4C46B13u, "Just a Scratch", "", Category::Task, 1, false},
    {0xAA6777D0u, "Lab Fees", "com_kbos_shop", Category::Contact, 1, false},
    {0x6D00A899u, "", "", Category::Task, 1, false},
    {0x5C2DDF0Au, "", "csc_eco_whale", Category::Character, 1, false},
    {0xBCDC8945u, "", "", Category::Contact, 1, true},
    {0x24291CCBu, "", "", Category::Contact, 1, true},
    {0x80117A7Fu, "", "", Category::Contact, 1, true},
    {0xA2C3E9CEu, "Bring Out the Chimp", "", Category::Character, 1, false},
    {0x9D6E8379u, "Gear Up", "", Category::Task, 1, false},
    {0xF4297B22u, "The Final Flush", "", Category::Character, 1, true},
    {0xD0BB271Eu, "The Chimpathon", "", Category::Character, 1, false},
    {0x5CC06D4Bu, "The Final Flush", "", Category::Character, 1, true},
    {0x9966545Cu, "The Final Flush", "", Category::Character, 1, true},
    {0x8E2C223Fu, "The Final Flush", "", Category::Character, 1, true},
    {0xBE16EF50u, "Unwanted Attention", "com_kbos_colat", Category::Contact, 1, false},
    {0x3A0F4AB6u, "Pipework", "", Category::Contact, 1, false},
    {0x8D1D5CB9u, "Hey Arnold!", "com_kbos_radr", Category::Contact, 1, false},
    {0xCF59487Du, "Island Dreams", "csc_trh_chart", Category::Character, 1, false},
    {0x435658D4u, "Treasure Hunter - Rivals", "csc_trh_rival", Category::Character, 1, false},
    {0x2BDCBCCFu, "Feng Shui", "com_sfh_mvfn", Category::Story, 1, false},
    {0x3DBD93B8u, "Flowers For a Lady", "", Category::Task, 1, false},
    {0x491D8680u, "If the Clothes Fit", "", Category::Contact, 1, true},
    {0xCCD62768u, "Keepsake", "", Category::Task, 1, false},
    {0x80685507u, "Pick Up Groceries", "", Category::Task, 1, false},
    {0xD04CA003u, "Go Home and Sleep", "", Category::Task, 1, false},
    {0x76020812u, "Coming Home", "", Category::Story, 1, true},
    {0x82F71C77u, "Coming Home", "", Category::Story, 1, false},
    {0x572D8934u, "", "", Category::Character, 1, true},
    {0x01928BEEu, "Skunk Apeology 101", "", Category::Character, 1, true},
    {0x9F49ABFBu, "", "", Category::Character, 1, true},
    {0x6F22C05Du, "", "", Category::Character, 1, true},
    {0x81774A5Au, "", "", Category::Character, 1, true},
    {0x5C799F59u, "", "", Category::Character, 1, true},
    {0xC981B3A2u, "Advanced Skunk Apeonomics", "", Category::Character, 1, true},
    {0xB8997E7Bu, "", "", Category::Character, 1, true},
    {0x0BD0775Au, "", "", Category::Character, 1, true},
    {0x04EA5AB7u, "Skunk Apeology 101", "", Category::Character, 1, true},
    {0x85B7DED5u, "", "", Category::Character, 1, true},
    {0x01A90CF1u, "Aerial Application", "", Category::Character, 1, true},
    {0xD67687FCu, "Aerial Application", "", Category::Character, 1, true},
    {0xD9181F44u, "Aerial Application", "", Category::Character, 1, true},
    {0xC0742DE7u, "Skunk Apeology 101", "css_mmgmp", Category::Character, 1, true},
    {0xBD0A420Bu, "", "", Category::Character, 1, true},
    {0x9F7E7AD5u, "Skunk Apeology 101", "", Category::Character, 1, true},
    {0xFCC153D8u, "Advanced Skunk Apeonomics", "", Category::Character, 1, true},
    {0xD4D493BCu, "Skunk Apeology 101", "", Category::Character, 1, true},
    {0xF113EA2Eu, "Skunk Apeology 101", "", Category::Character, 1, true},
    {0x72D5EF60u, "", "", Category::Character, 1, true},
    {0xAA31EBACu, "Retest Freddie's Defenses", "", Category::Character, 1, true},
    {0x286E9662u, "Buck Me", "int_bank", Category::Story, 1, false},
    {0xB3D95257u, "Bumper to Bumper", "csc_srs_ropes", Category::Character, 1, false},
    {0xB0A38666u, "", "", Category::Character, 1, true},
    {0x3B1E5B12u, "Buddy...?", "css_farmtr", Category::Character, 1, true},
    {0x85E346AFu, "", "", Category::Character, 1, true},
    {0x018E507Bu, "Down to Earth", "", Category::Contact, 1, false},
    {0x5CABCFC1u, "Jutting Cliff Meditation", "", Category::Character, 1, true},
    {0x7050A4E9u, "Lucia Tutorial Meditation", "", Category::Character, 1, true},
    {0x5E66F85Au, "Red Rocks Meditation", "", Category::Character, 1, true},
    {0x423031CCu, "Seaside Meditation", "", Category::Character, 1, true},
    {0xD88DF72Au, "Smooth Sand Meditation", "", Category::Character, 1, true},
    {0xE9AE2E0Bu, "Swamp Meditation", "", Category::Character, 1, true},
    {0x2A4822B9u, "Water Wheel Meditation", "", Category::Character, 1, true},
    {0x4AAAE4B5u, "Waterfall Meditation", "", Category::Character, 1, true},
    {0xA54D9AF2u, "Worn Stone Meditation", "", Category::Character, 1, true},
    {0xEA7EAE22u, "Clear Skies", "int_plnsh", Category::Story, 1, false},
    {0x9958F01Au, "Building a Life", "com_sfh_fltpk", Category::Contact, 1, true},
    {0xCD5BE500u, "Day Release", "bil_fun", Category::Story, 1, false},
    {0x8A13EAEBu, "Swamped", "int_air", Category::Story, 1, false},
    {0xC0247E09u, "Don Gone", "com_kbos_clean", Category::Contact, 1, false},
    {0x25012A4Du, "Recalibration", "ho_par_keyco", Category::Story, 1, false},
    {0x57992DCCu, "Tourist Trap", "", Category::Story, 1, false},
    {0xC86B8CD3u, "Tourist Trap", "", Category::Story, 1, false},
    {0x9FD70CADu, "Home Sweet Home", "bil_house", Category::Story, 1, true},
    {0x553AED00u, "Discharge Time", "bil_wheel", Category::Story, 1, true},
    {0xA03CE927u, "What's in the Bag?", "mtl_wake", Category::Story, 2, true},
    {0xC6BB4257u, "", "", Category::Task, 2, false},
    {0x9B64B0C9u, "", "", Category::Task, 2, false},
    {0x6F40F559u, "", "", Category::Task, 2, false},
    {0xD1A409AFu, "", "", Category::Task, 2, false},
    {0x65BFF777u, "Overnight Charges", "", Category::Contact, 2, true},
    {0x8B4CA7DEu, "Overnight Charges", "", Category::Contact, 2, true},
    {0x2ED28E2Cu, "Just Moved In", "", Category::Task, 2, false},
    {0x4D0DD718u, "Ambulance Chaser", "mtl_ambul", Category::Story, 2, false},
    {0x33EE17F7u, "Girls' Trip", "mtl_drive", Category::Story, 2, false},
    {0x898411BCu, "Play Nurse", "", Category::Story, 2, false},
    {0x8C9868E8u, "Play Nurse", "", Category::Story, 2, false},
    {0xE825169Cu, "", "", Category::Story, 2, false},
    {0x2485051Du, "Slam Dunk", "mtl_pain", Category::Story, 2, false},
    {0x5B56FAC9u, "Behind on Payments", "", Category::Task, 2, false},
    {0xC32DF869u, "Behind on Payments", "", Category::Task, 2, false},
    {0x0EA3EE18u, "Behind on Payments", "", Category::Task, 2, false},
    {0x2292A831u, "Behind on Payments", "", Category::Task, 2, false},
    {0x2C0933CEu, "Breakfast Run", "mtl_mont", Category::Story, 2, false},
    {0xA0E1218Eu, "Coffee Break", "ho_par_frint", Category::Story, 2, true},
    {0xE329558Eu, "", "", Category::Character, 2, true},
    {0x03BCA411u, "", "", Category::Character, 2, false},
    {0xA99F1F88u, "Dodo, Rise!", "", Category::Character, 2, false},
    {0x55527DFAu, "", "", Category::Character, 2, true},
    {0xBC294FC0u, "Missing Person", "", Category::Character, 2, true},
    {0xA2B2F7F5u, "Twin Flames", "", Category::Character, 2, false},
    {0x34FB193Bu, "Lucia Tutorial Meditation 02", "", Category::Character, 2, true},
    {0x577749AFu, "Non-Disclosure Agreement", "css_ufoara", Category::Character, 2, true},
    {0xCDCA69F0u, "Thrillbillies", "mtl_mud", Category::Story, 2, false},
    {0x66672A36u, "Veteran Hunted", "", Category::Character, 2, true},
    {0x0F9674A9u, "Twin Flames", "", Category::Character, 2, false},
    {0x5816F4A6u, "Dodo, Rise!", "", Category::Character, 2, false},
    {0xE6C723EBu, "Dodo, Rise!", "", Category::Character, 2, false},
    {0xA82AAEF8u, "Dodo, Rise!", "", Category::Character, 2, false},
    {0xC90CB045u, "Twin Flames", "", Category::Character, 2, false},
    {0x73087E8Fu, "Brother to Brother", "csc_srs_bybst", Category::Character, 2, false},
    {0x8B6D9DB7u, "Collect your Dominator Buggy", "", Category::Task, 2, false},
    {0xAB2090A3u, "Twist Wrist, Smash, Grab", "csc_drt_cnvy", Category::Character, 2, false},
    {0xC10AE38Au, "Pick Up the Transgressor", "", Category::Character, 2, true},
    {0xA038AC1Du, "Pick Up the Kit Car", "", Category::Character, 2, true},
    {0xAB30BA86u, "Pick Up the Mamba GT", "", Category::Character, 2, true},
    {0x51B9CEB4u, "Pick Up the Riata", "", Category::Character, 2, true},
    {0xBC739A75u, "Pick Up the Deviant", "", Category::Character, 2, true},
    {0x3580E071u, "Meditation Outro", "", Category::Character, 2, true},
    {0xAF9FDBBEu, "Afternoon Delight", "mtl_cont", Category::Story, 2, false},
    {0x54204C4Du, "Checking Out", "", Category::Story, 2, false},
    {0xCFF805D4u, "Checking Out", "", Category::Story, 2, false},
    {0xED45730Fu, "Welcome to Vice City", "clb_meet", Category::Story, 2, true},
    {0xB928CB97u, "Collect your '55 Vapid Stanier", "", Category::Task, 3, false},
    {0x40023181u, "The Unknown Stuntman", "", Category::Character, 3, false},
    {0x5B4288FAu, "Trial by Tire", "", Category::Character, 3, false},
    {0x9E85318Eu, "Trial by Tire", "", Category::Character, 3, false},
    {0xB2150F00u, "Dealer's Choice", "clb_deal", Category::Story, 3, false},
    {0x767AF876u, "", "", Category::Character, 3, true},
    {0x4A8A2D73u, "", "", Category::Character, 3, true},
    {0xD4A3EF99u, "", "", Category::Character, 3, true},
    {0xF1306EC9u, "", "", Category::Character, 3, true},
    {0x64E2D10Eu, "SAY YES TO YIELD", "", Category::Character, 3, true},
    {0x6ABA5177u, "", "", Category::Character, 3, true},
    {0x9D391944u, "", "", Category::Character, 3, true},
    {0xB4C0596Eu, "", "", Category::Character, 3, true},
    {0x6B46D728u, "", "", Category::Character, 3, true},
    {0x24069D6Fu, "Quit Your Job, Sell Your House", "", Category::Character, 3, false},
    {0x04D74313u, "SAY YES TO YIELD", "", Category::Character, 3, true},
    {0xBF972A57u, "Quit Your Job, Sell Your House", "", Category::Character, 3, false},
    {0x7D0D6AAEu, "AudaCity Stunts: Downtown", "", Category::Character, 3, false},
    {0x9CE73934u, "AudaCity Stunts: VCIA", "", Category::Character, 3, false},
    {0x353F29E8u, "Catching a Whale", "csc_stu_plane", Category::Character, 3, false},
    {0x85CECCC6u, "The AudaCity", "csc_stu_party", Category::Character, 3, false},
    {0x1654C7A8u, "Dubious Provenance", "", Category::Story, 3, false},
    {0xACFD0B83u, "Dubious Provenance", "", Category::Story, 3, true},
    {0x7F06C74Cu, "Dubious Provenance", "", Category::Story, 3, false},
    {0x9A2D377Cu, "Dubious Provenance", "", Category::Story, 3, false},
    {0x18F3B1E4u, "Dubious Provenance", "ant_srch", Category::Story, 3, false},
    {0x79A9F8C7u, "Dubious Provenance", "ant_give", Category::Story, 3, true},
    {0xC0EEA94Fu, "Explore Capri Together", "", Category::Task, 3, false},
    {0xDDE63EAEu, "Dubious Provenance", "ant_chase", Category::Story, 3, false},
    {0x6BECA975u, "Mami Knows Best", "csc_mom_flip", Category::Character, 3, false},
    {0x3F7D2082u, "Boobie Time", "com_cbo_cbint", Category::Contact, 3, false},
    {0xD0D962A8u, "Tyrone", "com_deal_intr", Category::Contact, 3, true},
    {0x2AEA11A4u, "Meet the Heders", "rob_veh", Category::Story, 3, false},
    {0x2E9AD343u, "Climbing the Cellerichain", "", Category::Character, 3, false},
    {0x9006DDC1u, "Climbing the Cellerichain", "", Category::Character, 3, false},
    {0x1E937D02u, "Climbing the Cellerichain", "", Category::Character, 3, false},
    {0xFD33344Du, "Maritime Disputes", "csc_trh_plane", Category::Character, 3, false},
    {0x02D89377u, "Climbing the Cellerichain", "", Category::Character, 3, false},
    {0xCCCDF502u, "Climbing the Cellerichain", "", Category::Character, 3, false},
    {0xFE30D3AAu, "Climbing the Cellerichain", "", Category::Character, 3, false},
    {0x3F16B037u, "PEACH!", "csc_mlm_initi", Category::Character, 3, false},
    {0x8A571D20u, "Read the Label", "", Category::Character, 3, false},
    {0xB97E0D5Fu, "Puff Puff Pass", "csc_mlm_wrhs", Category::Character, 3, false},
    {0xDC43C745u, "Here, Kitty Kitty", "", Category::Contact, 3, true},
    {0x2A54BD24u, "Car Service", "", Category::Contact, 3, false},
    {0x93812CA8u, "Collect your Venturas BLVD Elegy", "", Category::Task, 3, false},
    {0x10BB0C98u, "First Impressions", "rob_drive", Category::Story, 3, false},
    {0xB093FCCDu, "", "", Category::Task, 3, false},
    {0x180036EAu, "Top Billing", "clb_scuff", Category::Story, 3, false},
    {0x6DA1950Fu, "Crosstown Traffic", "", Category::Story, 3, false},
    {0xC3253109u, "Crosstown Traffic", "", Category::Story, 3, false},
    {0x85AD5E13u, "Credit Check", "rob_bank", Category::Story, 3, false},
    {0x3778FCBEu, "Mall Rats", "csc_drt_mall", Category::Character, 3, false},
    {0xC9C24DE2u, "The Impaler", "csc_drt_prep", Category::Character, 3, true},
    {0x48AEC03Au, "Hometown Heroes", "csc_drt_final", Category::Character, 3, false},
    {0x6E99A861u, "Caught Slipping", "bil_red", Category::Story, 3, false},
    {0x3CF5D21Bu, "Ride or Die", "clb_steal", Category::Story, 3, false},
    {0xC7C740D8u, "Sinfrontera National Bank", "ban_setup", Category::Story, 3, false},
    {0xFA81A355u, "Security Expert", "ban_rescu", Category::Story, 3, true},
    {0x8E675A9Fu, "Company Property", "ban_explo", Category::Story, 3, false},
    {0x8A7DD197u, "Safe Word", "ban_safe", Category::Story, 3, false},
    {0x3C2471D2u, "", "", Category::Task, 3, false},
    {0x685239C0u, "The Missing Link", "ban_carte", Category::Story, 3, false},
    {0x1541778Fu, "Cooties", "clb_video", Category::Story, 3, false},
    {0xC8DC351Cu, "Pick Up Shayna", "", Category::Character, 3, true},
    {0xA3D087E0u, "The Last Mile: Backseat Pilot", "", Category::Contact, 3, true},
    {0x4AAD5602u, "The Last Mile: Stormy Weather", "", Category::Contact, 3, true},
    {0x3F58776Fu, "", "", Category::Contact, 3, true},
    {0x0EFCBAEFu, "The Last Mile: Over and Out", "", Category::Contact, 3, true},
    {0x1C44A526u, "South Leonida Real Estate", "csc_mom_msevn", Category::Character, 3, false},
    {0x85EB6AB9u, "Hidden Charges", "ban_pkbmb", Category::Story, 3, false},
    {0xAAAC9F8Au, "Bricked Up", "clb_tower", Category::Story, 3, false},
    {0xB90DD244u, "The Cartel Heist", "ban_final", Category::Story, 3, false},
    {0xE095F276u, "Ocean Beach", "", Category::Story, 3, true},
    {0x14145070u, "Ocean Beach", "mny_hotel", Category::Story, 3, false},
    {0xF43E37C2u, "Another Life", "sfh_taxi", Category::Story, 4, true},
    {0x9737FFD0u, "", "", Category::Character, 4, true},
    {0xD57E1F9Au, "Tip Line Photo", "", Category::Character, 4, true},
    {0xA1B3E551u, "", "", Category::Character, 4, true},
    {0x3515AEE3u, "Lawyer Up", "csc_dig_data", Category::Character, 4, false},
    {0x9545B768u, "Heavy Lifting", "air_tail", Category::Story, 4, false},
    {0x92B06BCDu, "Bad Driver!", "", Category::Contact, 4, false},
    {0xE762D7FAu, "It's a Date!", "", Category::Task, 4, false},
    {0x5B2FAC83u, "Company Cars", "mny_car", Category::Story, 4, false},
    {0xA898E844u, "Party Hard", "mny_party", Category::Story, 4, false},
    {0xD897FCC6u, "Photo/Shoot", "clb_heli", Category::Story, 4, false},
    {0xFDB3F3ECu, "", "", Category::Story, 4, true},
    {0x1EC7958Du, "Delivery Day", "com_show_trailer", Category::Contact, 4, false},
    {0x556D6294u, "Dre'Quan's Gift", "", Category::Task, 4, false},
    {0xDCF93FD1u, "", "", Category::Task, 4, false},
    {0xF4E396F2u, "Making Gainz", "air_train", Category::Story, 4, false},
    {0x8B6C9445u, "Risen From the Ashes", "", Category::Task, 4, false},
    {0x86241177u, "Blood Sweat and Gear", "com_up_bbwor", Category::Contact, 4, true},
    {0xC4006BEDu, "Watch It", "clb_promo", Category::Story, 4, false},
    {0x20AEA9DCu, "Too Much Baggage", "air_scope", Category::Story, 4, false},
    {0xF6CC073Bu, "Adventures in Babysitting", "mny_escrt", Category::Story, 4, false},
    {0x6F6B1A5Du, "Child's Play", "", Category::Story, 4, false},
    {0x877CB7ACu, "Amateur Hour", "air_bus", Category::Story, 4, false},
    {0xAFDA6AF7u, "Cash Injections", "air_beach", Category::Story, 4, false},
    {0xE6700EEAu, "Fresh Evidence", "clb_evi", Category::Story, 4, false},
    {0xA6757BD6u, "Dirty Work", "air_gang", Category::Story, 4, false},
    {0x7D77DE74u, "Child's Play", "mny_kidnp", Category::Story, 4, false},
    {0x53771CA4u, "Child's Play", "mny_kidnp", Category::Story, 4, false},
    {0xBAC3B1A5u, "Power Play", "air_truck", Category::Story, 4, false},
    {0x1FDF224Fu, "Close Surveillance", "air_drone", Category::Story, 4, false},
    {0x427A4991u, "Delivery Method", "air_hack", Category::Story, 4, false},
    {0x23DCA5C3u, "Team Building", "air_recru", Category::Story, 4, false},
    {0xD9573744u, "Fully Catered", "", Category::Story, 4, false},
    {0x8DBD397Bu, "Fully Catered", "", Category::Story, 4, false},
    {0xBF3459D5u, "Fully Catered", "", Category::Story, 4, false},
    {0xE187592Cu, "Headliners", "clb_party", Category::Story, 4, false},
    {0x10FFCE8Du, "VCIA Takedown", "", Category::Story, 4, false},
    {0xD734A81Du, "VCIA Takedown", "", Category::Story, 4, false},
    {0x905FCFFCu, "Sunset", "rob_death", Category::Story, 4, false},
    {0xD56CD134u, "Starting From Zero", "bil_confr", Category::Story, 4, true},
    {0x5D9F71F5u, "Bird in the Hand", "coa_helis", Category::Story, 5, true},
    {0x12D68F90u, "Taking Liberties", "bil_boss", Category::Story, 5, true},
    {0xD737BF42u, "VC Baby", "bil_preg", Category::Story, 5, false},
    {0x531D79BBu, "Doggie Bag", "coa_dog", Category::Story, 5, false},
    {0x2D95FB88u, "Operation Savage Glory", "coa_ship", Category::Story, 5, true},
    {0x807C964Bu, "Operation Savage Glory", "coa_raid", Category::Story, 5, true},
    {0x1E722157u, "", "", Category::Character, 5, true},
    {0x81D9FD4Cu, "", "", Category::Character, 5, true},
    {0xA03CAEC5u, "Honest Abe", "bil_law", Category::Story, 5, false},
    {0xF729F426u, "Protective Custody", "bil_preci", Category::Story, 5, false},
    {0x35697AD2u, "The End of the Road", "", Category::Story, 5, true},
    {0x79791CD0u, "The End of the Road", "", Category::Story, 5, true},
    {0x0057BCB7u, "The End of the Road", "", Category::Story, 5, true},
    {0x5CBA76FAu, "The End of the Road", "", Category::Story, 5, true},
    {0x69F1DEC8u, "The End of the Road", "", Category::Story, 5, true},
    {0x90F3F919u, "The End of the Road", "", Category::Story, 5, true},
    {0x9897C896u, "The End of the Road", "", Category::Story, 5, true},
}};

constexpr const Mission* find(uint32_t node) noexcept
{
    for (const auto& mission : missions) {
        if (mission.node == node)
            return &mission;
    }
    return nullptr;
}

constexpr char ascii_lower(char ch) noexcept
{
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

constexpr bool same_name(std::string_view left, std::string_view right) noexcept
{
    if (left.size() != right.size())
        return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (ascii_lower(left[i]) != ascii_lower(right[i]))
            return false;
    }
    return true;
}

inline const Mission* find(std::string_view name, bool& ambiguous) noexcept
{
    ambiguous = false;
    if (name.empty())
        return nullptr;
    if (name.starts_with("0x") || name.starts_with("0X")) {
        uint32_t node = 0;
        const auto end = name.data() + name.size();
        const auto result = std::from_chars(name.data() + 2, end, node, 16);
        return result.ec == std::errc{} && result.ptr == end ? find(node) : nullptr;
    }

    const Mission* match = nullptr;
    for (const auto& mission : missions) {
        if (!same_name(name, mission.id) && !same_name(name, mission.title))
            continue;
        if (match) {
            ambiguous = true;
            return nullptr;
        }
        match = &mission;
    }
    return match;
}

} // namespace vise::story
