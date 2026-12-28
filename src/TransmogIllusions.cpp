#include "Transmog.h"
#include <algorithm>
#include <iterator>

// XorWoW: weapon illusions. The glow of an equipped weapon can be replaced by the glow of another
// enchantment, or removed, without touching the weapon's real enchantments.
namespace
{
    // SpellItemEnchantment.dbc entries, one per distinct enchantment glow in the client, all of them open
    // to every player whatever the realm's level cap. The names are in the addon's
    // features/illusions.lua, keep both lists in step.
    constexpr uint32 ILLUSIONS[] =
    {
        803,  // Fiery Weapon
        1894, // Icy Chill
        1900, // Crusader
        1898, // Lifestealing
        1899, // Unholy Weapon
        1896, // Superior Impact
        1897, // Superior Striking
        943,  // Striking
        1904, // Major Intellect
        3846, // Major Healing
        249,  // Beastslayer
        2564, // Agility
        2668, // Potency
        2673, // Mongoose
        2667, // Savagery
        2672, // Soulfrost
        2671, // Sunfire
        2669, // Major Spellpower
        2674, // Spellsurge
        3225, // Executioner
        3273, // Deathfrost
        3093, // Consecrated Weapon
        3370, // Rune of Razorice
        26,   // Frost Oil
        7,    // Deadly Poison
        5,    // Flametongue Weapon
        2,    // Frostbrand Weapon
        283,  // Windfury Weapon
        29,   // Rockbiter Weapon
        2506, // Elemental Sharpening Stone
        1606, // Greater Potency
        3789, // Berserking
        3870, // Blood Draining
        3869, // Blade Ward
        3854, // Staff - Greater Spellpower
        3855, // Staff - Spellpower
    };
}

bool Transmog::IsIllusionSlot(uint8 slot)
{
    return slot == EQUIPMENT_SLOT_MAINHAND || slot == EQUIPMENT_SLOT_OFFHAND;
}

// Shields and held items keep their own look, and so do fishing poles.
bool Transmog::CanShowIllusion(uint8 slot, Item const* item)
{
    return item && IsIllusionSlot(slot) && item->GetTemplate()->Class == ITEM_CLASS_WEAPON &&
        item->GetTemplate()->SubClass != ITEM_SUBCLASS_WEAPON_FISHING_POLE;
}

std::vector<uint32> Transmog::GetAvailableIllusions()
{
    return { std::begin(ILLUSIONS), std::end(ILLUSIONS) };
}

bool Transmog::IsValidIllusion(uint32 enchantId)
{
    return enchantId == NO_GLOW_ILLUSION ||
        std::find(std::begin(ILLUSIONS), std::end(ILLUSIONS), enchantId) != std::end(ILLUSIONS);
}

// Removing the glow is free, like hiding an armor slot.
uint32 Transmog::GetIllusionCost(uint32 enchantId) const
{
    return enchantId == 0 || enchantId == NO_GLOW_ILLUSION ? 0 : PriceCopper;
}

void Transmog::LoadPlayerIllusions(ObjectGuid guid)
{
    std::array<uint32, EQUIPMENT_SLOT_END> localSlots;
    localSlots.fill(0);
    bool any = false;

    if (QueryResult result = CharacterDatabase.Query("SELECT Slot, Enchant FROM mod_transmog_plus_illusions WHERE Owner = {}", guid.GetCounter()))
    {
        do
        {
            uint8 slot = (*result)[0].Get<uint8>();
            uint32 enchantId = (*result)[1].Get<uint32>();
            if (!IsIllusionSlot(slot) || !IsValidIllusion(enchantId))
                continue;

            localSlots[slot] = enchantId;
            any = true;
        } while (result->NextRow());
    }

    std::unique_lock<std::shared_mutex> lock(slotMapMutex);
    if (any)
        illusionMap[guid] = localSlots;
    else
        illusionMap.erase(guid);
}

uint32 Transmog::GetSlotIllusion(ObjectGuid guid, uint8 slot) const
{
    if (!IsIllusionSlot(slot))
        return 0;

    std::shared_lock<std::shared_mutex> lock(slotMapMutex);
    auto it = illusionMap.find(guid);
    return it == illusionMap.end() ? 0 : it->second[slot];
}

// Zero gives the weapon its own glow back.
void Transmog::SetSlotIllusion(Player* player, uint8 slot, uint32 enchantId)
{
    if (!IsIllusionSlot(slot))
        return;

    ObjectGuid guid = player->GetGUID();
    {
        // A new entry is value-initialized, so the other slot starts without an illusion.
        std::unique_lock<std::shared_mutex> lock(slotMapMutex);
        illusionMap[guid][slot] = enchantId;
    }

    if (enchantId == 0)
        CharacterDatabase.Execute("DELETE FROM mod_transmog_plus_illusions WHERE Owner = {} AND Slot = {}", guid.GetCounter(), slot);
    else
        CharacterDatabase.Execute("REPLACE INTO mod_transmog_plus_illusions (Owner, Slot, Enchant) VALUES ({}, {}, {})", guid.GetCounter(), slot, enchantId);
}

TransmogApplyResult Transmog::ApplyIllusion(Player* player, uint8 slot, uint32 enchantId)
{
    if (!player || !IsIllusionSlot(slot))
        return TransmogApplyResult::InvalidSlot;

    if (GetSlotIllusion(player->GetGUID(), slot) == enchantId)
        return TransmogApplyResult::AlreadyApplied;

    // Going back to the weapon's own glow is always possible.
    if (enchantId != 0)
    {
        Item* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (!item)
            return TransmogApplyResult::EmptySlot;

        if (!CanShowIllusion(slot, item) || !IsValidIllusion(enchantId))
            return TransmogApplyResult::InvalidAppearance;

        uint32 cost = GetIllusionCost(enchantId);
        if (cost > 0)
        {
            if (!player->HasEnoughMoney(cost))
                return TransmogApplyResult::NotEnoughMoney;
            player->ModifyMoney(-static_cast<int32>(cost), false);
        }
    }

    SetSlotIllusion(player, slot, enchantId);
    RefreshSlot(player, slot);
    return TransmogApplyResult::Success;
}

// The visible enchantment field: permanent enchantment in the low half, temporary in the high half.
uint32 Transmog::GetRealVisibleEnchant(Item const* item)
{
    if (!item)
        return 0;
    return item->GetEnchantmentId(PERM_ENCHANTMENT_SLOT) | (item->GetEnchantmentId(TEMP_ENCHANTMENT_SLOT) << 16);
}

// Returns false when the weapon shows its own glow. An illusion clears the temporary half too,
// or a poison, oil or shaman imbue would show instead of it.
bool Transmog::GetIllusionVisibleEnchant(Player const* player, uint8 slot, Item const* item, uint32& visibleEnchant) const
{
    if (!CanShowIllusion(slot, item))
        return false;

    uint32 illusion = GetSlotIllusion(player->GetGUID(), slot);
    if (illusion == 0)
        return false;

    visibleEnchant = illusion == NO_GLOW_ILLUSION ? 0 : illusion;
    return true;
}
