#include "Transmog.h"

// Restore slot overrides before visible-item refreshes run for the player.
void Transmog::LoadPlayerSlots(ObjectGuid guid)
{
    std::array<uint32, EQUIPMENT_SLOT_END> localSlots;
    localSlots.fill(0);

    QueryResult result = CharacterDatabase.Query("SELECT Slot, FakeEntry FROM mod_transmog_plus WHERE Owner = {}", guid.GetCounter());
    if (result)
    {
        do
        {
            uint8 slot = (*result)[0].Get<uint8>();
            uint32 fakeEntry = (*result)[1].Get<uint32>();
// Ignore stale rows so invalid database data cannot affect login.
            if (slot >= EQUIPMENT_SLOT_END)
                continue;
            if (fakeEntry == HIDDEN_ITEM_ID && !TransmogRules_IsArmorSlot(slot))
                continue;
            if (fakeEntry == HIDDEN_ITEM_ID || sObjectMgr->GetItemTemplate(fakeEntry))
                localSlots[slot] = fakeEntry;
        } while (result->NextRow());
    }

    LoadPlayerIllusions(guid);

    std::unique_lock<std::shared_mutex> lock(slotMapMutex);
    slotMap[guid] = localSlots;
}

// Slot state is removed from memory when the player leaves the world.
void Transmog::UnloadPlayerSlots(ObjectGuid guid)
{
    std::unique_lock<std::shared_mutex> lock(slotMapMutex);
    slotMap.erase(guid);
    illusionMap.erase(guid);
    stockWingsPlayers.erase(guid);
}

// A zero entry removes the override; other entries replace it in storage.
void Transmog::SetSlotAppearance(Player* player, uint8 slot, uint32 fakeEntry)
{
    if (slot >= EQUIPMENT_SLOT_END)
        return;

    ObjectGuid guid = player->GetGUID();

    {
        std::unique_lock<std::shared_mutex> lock(slotMapMutex);
        slotMap[guid][slot] = fakeEntry;
    }

    if (fakeEntry == 0)
        CharacterDatabase.Execute("DELETE FROM mod_transmog_plus WHERE Owner = {} AND Slot = {}", guid.GetCounter(), slot);
    else
        CharacterDatabase.Execute("REPLACE INTO mod_transmog_plus (Owner, Slot, FakeEntry) VALUES ({}, {}, {})", guid.GetCounter(), slot, fakeEntry);
}

// Missing or invalid slots intentionally resolve to no appearance.
uint32 Transmog::GetSlotAppearance(ObjectGuid guid, uint8 slot) const
{
    if (slot >= EQUIPMENT_SLOT_END)
        return 0;

    std::shared_lock<std::shared_mutex> lock(slotMapMutex);
    auto it = slotMap.find(guid);
    if (it == slotMap.end())
        return 0;
    return it->second[slot];
}

// Apply the stored appearance through the normal player visible-item fields.
void Transmog::ApplySlot(Player* player, uint8 slot, Item* item)
{
    if (slot >= EQUIPMENT_SLOT_END)
        return;

    uint16 index = GetVisibleItemIndex(slot);
    uint32 entry = GetVisibleEntryForSlot(player, slot, item);
    uint32 fakeEntry = item ? GetSlotAppearance(player->GetGUID(), slot) : 0;

    player->SetUInt32Value(index, entry);

    if (!item)
    {
        player->SetUInt32Value(index + 1, 0);
        return;
    }

    if (fakeEntry == HIDDEN_ITEM_ID && TransmogRules_IsArmorSlot(slot))
    {
        player->SetUInt16Value(index + 1, 0, 0);
        player->SetUInt16Value(index + 1, 1, 0);
    }
    else
    {
        player->SetUInt16Value(index + 1, 0, item->GetEnchantmentId(PERM_ENCHANTMENT_SLOT));
        player->SetUInt16Value(index + 1, 1, item->GetEnchantmentId(TEMP_ENCHANTMENT_SLOT));
    }

    // XorWoW: the core rewrites this field when an enchantment is applied, so the unit script patches
    // outgoing updates as well; writing it here keeps it non-zero, or it would not be sent at all.
    uint32 visibleEnchant;
    if (GetIllusionVisibleEnchant(player, slot, item, visibleEnchant))
        player->SetUInt32Value(index + 1, visibleEnchant);
}

// Reapply one slot after equipment, appearance, or visibility state changes.
void Transmog::RefreshSlot(Player* player, uint8 slot)
{
    if (slot >= EQUIPMENT_SLOT_END)
        return;

    Item* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
    player->SetVisibleItemSlot(slot, item);

    // XorWoW: the field can already hold the new value while clients were sent a patched one.
    if (IsIllusionSlot(slot))
        player->ForceValuesUpdateAtIndex(GetVisibleItemIndex(slot) + 1);
}

// Login and broad state changes refresh every equipment slot together.
void Transmog::RefreshAllSlots(Player* player)
{
    for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        RefreshSlot(player, slot);
}

// Clear persisted overrides without changing the player equipment itself.
void Transmog::ClearAllSlots(Player* player)
{
    ObjectGuid guid = player->GetGUID();
    {
        std::unique_lock<std::shared_mutex> lock(slotMapMutex);
        auto it = slotMap.find(guid);
        if (it != slotMap.end())
            it->second.fill(0);
        illusionMap.erase(guid);
    }
    CharacterDatabase.Execute("DELETE FROM mod_transmog_plus WHERE Owner = {}", guid.GetCounter());
    CharacterDatabase.Execute("DELETE FROM mod_transmog_plus_illusions WHERE Owner = {}", guid.GetCounter());
}

// Selection is UI state and defaults to the first equipment slot.
uint8 Transmog::GetSelectedSlot(ObjectGuid guid) const
{
    std::shared_lock<std::shared_mutex> lock(slotMapMutex);
    auto it = selectionCache.find(guid);
    if (it == selectionCache.end())
        return EQUIPMENT_SLOT_END;
    return it->second;
}

// The selected slot is kept separate from persisted appearance data.
void Transmog::SetSelectedSlot(ObjectGuid guid, uint8 slot)
{
    std::unique_lock<std::shared_mutex> lock(slotMapMutex);
    selectionCache[guid] = slot;
}

void Transmog::ClearSelection(ObjectGuid guid)
{
    std::unique_lock<std::shared_mutex> lock(slotMapMutex);
    selectionCache.erase(guid);
}

// XorWoW: after a repair the client redraws the repaired items with their own look although the
// visible-item fields still hold the transmog. Send this player's own client the real entries for
// a moment, then the transmog again, so the fields change and the client redraws them.
void Transmog::ResendVisibleItems(Player* player)
{
    ObjectGuid guid = player->GetGUID();

    auto forceTransmogSlots = [this, player]()
    {
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            Item* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (item && GetClientEntryForSlot(player, slot, item) != item->GetEntry())
                player->ForceValuesUpdateAtIndex(GetVisibleItemIndex(slot));

            uint32 visibleEnchant;
            if (GetIllusionVisibleEnchant(player, slot, item, visibleEnchant))
                player->ForceValuesUpdateAtIndex(GetVisibleItemIndex(slot) + 1);
        }
    };

    // The repair's own item updates go out this tick; flip the fields on the following ones.
    player->m_Events.AddEventAtOffset([this, player, guid, forceTransmogSlots]()
    {
        {
            std::unique_lock<std::shared_mutex> lock(slotMapMutex);
            rawVisiblePlayers.insert(guid);
        }
        forceTransmogSlots();

        player->m_Events.AddEventAtOffset([this, player, guid, forceTransmogSlots]()
        {
            {
                std::unique_lock<std::shared_mutex> lock(slotMapMutex);
                rawVisiblePlayers.erase(guid);
            }
            forceTransmogSlots();
        }, 250ms);
    }, 250ms);
}

bool Transmog::IsSendingRawVisible(ObjectGuid guid) const
{
    std::shared_lock<std::shared_mutex> lock(slotMapMutex);
    return rawVisiblePlayers.contains(guid);
}
