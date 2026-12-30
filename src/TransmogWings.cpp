#include "Transmog.h"
#include "Chat.h"

// XorWoW: the wings of the warlock tier 6 helm. Its stock model spreads them on a jump or a roar;
// the client patch has a second one that spreads them every 30 seconds, on an item entry of its own
// (Patch-Z, scripts/client-patch/fix_malefic_wings.py). /roar switches a character between the two.
namespace
{
    constexpr uint32 HOOD_OF_THE_MALEFIC = 31051;
}

// Characters show the loop unless they are in the table.
void Transmog::LoadPlayerWings(Player* player)
{
    if (player->getClass() != CLASS_WARLOCK)
        return;

    ObjectGuid guid = player->GetGUID();
    if (!CharacterDatabase.Query("SELECT 1 FROM mod_transmog_plus_wings WHERE Owner = {}", guid.GetCounter()))
        return;

    {
        std::unique_lock<std::shared_mutex> lock(slotMapMutex);
        stockWingsPlayers.insert(guid);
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
    return stockWingsPlayers.contains(player->GetGUID()) ? HOOD_OF_THE_MALEFIC : LOOPING_WINGS_HOOD;
}

void Transmog::ToggleWings(Player* player)
{
    Item const* helm = player->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_HEAD);
    if (GetVisibleEntryForSlot(player, EQUIPMENT_SLOT_HEAD, helm) != HOOD_OF_THE_MALEFIC)
        return;

    ObjectGuid guid = player->GetGUID();
    bool looping;
    {
        std::unique_lock<std::shared_mutex> lock(slotMapMutex);
        looping = stockWingsPlayers.erase(guid) > 0;
        if (!looping)
            stockWingsPlayers.insert(guid);
    }

    if (looping)
        CharacterDatabase.Execute("DELETE FROM mod_transmog_plus_wings WHERE Owner = {}", guid.GetCounter());
    else
        CharacterDatabase.Execute("REPLACE INTO mod_transmog_plus_wings (Owner) VALUES ({})", guid.GetCounter());

    player->ForceValuesUpdateAtIndex(GetVisibleItemIndex(EQUIPMENT_SLOT_HEAD));

    ChatHandler(player->GetSession()).SendSysMessage(looping
        ? "Hood of the Malefic: your wings now spread every 30 seconds. /roar to switch back to normal."
        : "Hood of the Malefic: your wings are back to normal and only spread when you jump or roar. "
          "/roar to loop them.");
}
