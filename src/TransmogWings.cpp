#include "Transmog.h"
#include "Chat.h"

// XorWoW: the wings of the warlock tier 6 helm. The client patch has its model spread them with 30
// seconds in between, and a second one with 3 seconds, on an item entry of its own (Patch-Z,
// scripts/client-patch/fix_malefic_wings.py). /roar switches a character between the two.
namespace
{
    constexpr uint32 HOOD_OF_THE_MALEFIC = 31051;
}

// Characters in the table have the 3 second wings.
void Transmog::LoadPlayerWings(Player* player)
{
    if (player->getClass() != CLASS_WARLOCK)
        return;

    ObjectGuid guid = player->GetGUID();
    if (!CharacterDatabase.Query("SELECT 1 FROM mod_transmog_plus_wings WHERE Owner = {}", guid.GetCounter()))
        return;

    {
        std::unique_lock<std::shared_mutex> lock(slotMapMutex);
        fastWingsPlayers.insert(guid);
    }

    // The field itself holds the hood either way, only what the clients are sent differs.
    player->ForceValuesUpdateAtIndex(GetVisibleItemIndex(EQUIPMENT_SLOT_HEAD));
}

// The entry clients are sent for a slot, whether the hood is worn or is a transmog.
uint32 Transmog::GetClientEntryForSlot(Player const* player, uint8 slot, Item const* item) const
{
    uint32 entry = GetVisibleEntryForSlot(player, slot, item);
    if (slot != EQUIPMENT_SLOT_HEAD || entry != HOOD_OF_THE_MALEFIC)
        return entry;

    std::shared_lock<std::shared_mutex> lock(slotMapMutex);
    return fastWingsPlayers.contains(player->GetGUID()) ? FAST_WINGS_HOOD : HOOD_OF_THE_MALEFIC;
}

void Transmog::ToggleWings(Player* player)
{
    Item const* helm = player->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_HEAD);
    if (GetVisibleEntryForSlot(player, EQUIPMENT_SLOT_HEAD, helm) != HOOD_OF_THE_MALEFIC)
        return;

    ObjectGuid guid = player->GetGUID();
    bool fast;
    {
        std::unique_lock<std::shared_mutex> lock(slotMapMutex);
        fast = fastWingsPlayers.erase(guid) == 0;
        if (fast)
            fastWingsPlayers.insert(guid);
    }

    if (fast)
        CharacterDatabase.Execute("REPLACE INTO mod_transmog_plus_wings (Owner) VALUES ({})", guid.GetCounter());
    else
        CharacterDatabase.Execute("DELETE FROM mod_transmog_plus_wings WHERE Owner = {}", guid.GetCounter());

    player->ForceValuesUpdateAtIndex(GetVisibleItemIndex(EQUIPMENT_SLOT_HEAD));

    ChatHandler(player->GetSession()).SendSysMessage(fast
        ? "Hood of the Malefic: your wings now wait 3 seconds between spreads. /roar for 30 seconds."
        : "Hood of the Malefic: your wings now wait 30 seconds between spreads. /roar for 3 seconds.");
}
