#include "Transmog.h"
#include "TransmogAddonProtocol.h"
#include "Chat.h"
#include "LootMgr.h"

// Player hooks maintain account collections and slot state across lifecycle events.
class TransmogPlayerScript : public PlayerScript
{
public:
    TransmogPlayerScript() : PlayerScript("TransmogPlayerScript", {
        PLAYERHOOK_ON_LOGIN,
        PLAYERHOOK_ON_LOGOUT,
        PLAYERHOOK_ON_DELETE,
        PLAYERHOOK_ON_EQUIP,
        PLAYERHOOK_ON_STORE_NEW_ITEM,
        PLAYERHOOK_ON_UNEQUIP_ITEM,
        PLAYERHOOK_ON_LEARN_SPELL,
        PLAYERHOOK_ON_AFTER_SET_VISIBLE_ITEM_SLOT,
        PLAYERHOOK_ON_BEFORE_DURABILITY_REPAIR,
        PLAYERHOOK_ON_AFTER_MOVE_ITEM_TO_INVENTORY,
        PLAYERHOOK_ON_BEFORE_SEND_LOOT,
        PLAYERHOOK_ON_LOOT_ROLL_START,
        PLAYERHOOK_ON_TEXT_EMOTE
    }) { }

// Load shared account data before applying stored visible appearances.
    void OnPlayerLogin(Player* player) override
    {
        uint32 accountId = player->GetSession()->GetAccountId();
        sTransmog->LoadCollectionForAccount(accountId);

        {
            std::unique_lock<std::shared_mutex> lock(sTransmog->collectionMutex);
            // Keep the account cache alive until the last character using it logs out.
            ++sTransmog->collectionRefCounts[accountId];
        }

        sTransmog->LoadPlayerSlots(player->GetGUID());
        sTransmog->RefreshAllSlots(player);
        sTransmog->LoadPlayerWings(player);
    }

// Release both per-player state and the account cache reference.
    void OnPlayerLogout(Player* player) override
    {
        sTransmog->UnloadPlayerSlots(player->GetGUID());
        sTransmog->ClearSelection(player->GetGUID());
        {
            std::unique_lock<std::shared_mutex> lock(sTransmog->slotMapMutex);
            sTransmog->rawVisiblePlayers.erase(player->GetGUID());
        }
        sTransmog->UnrefCollectionForAccount(player->GetSession()->GetAccountId());
    }

// Character-owned slot records must not survive character deletion.
    void OnPlayerDelete(ObjectGuid guid, uint32) override
    {
        CharacterDatabase.Execute("DELETE FROM mod_transmog_plus WHERE Owner = {}", guid.GetCounter());
        CharacterDatabase.Execute("DELETE FROM mod_transmog_plus_illusions WHERE Owner = {}", guid.GetCounter());
        CharacterDatabase.Execute("DELETE FROM mod_transmog_plus_wings WHERE Owner = {}", guid.GetCounter());
    }

// Add the item's look to the account collection; the hooks below decide when that happens.
    static void CollectAppearance(Player* player, Item* item)
    {
        if (item)
            CollectAppearance(player, item->GetTemplate());
    }

    static void CollectAppearance(Player* player, ItemTemplate const* itemTemplate)
    {
        if (!player || !itemTemplate)
            return;

        // XorWoW: playerbots never visit the transmogrifier; keep their ~200 accounts out of the collection table.
        if (player->GetSession()->IsBot())
            return;

        // Only the UnlockOnObtain hooks ever pass a token: it cannot be equipped.
        if (itemTemplate->Class == ITEM_CLASS_MISC)
        {
            CollectTokenPieces(player, itemTemplate->ItemId);
            return;
        }

        if (itemTemplate->Class != ITEM_CLASS_ARMOR && itemTemplate->Class != ITEM_CLASS_WEAPON)
            return;

        if (TransmogRules_CanNeverTransmog(itemTemplate))
            return;

        uint32 accountId = player->GetSession()->GetAccountId();
        uint32 itemId = itemTemplate->ItemId;

        sTransmog->LoadCollectionForAccount(accountId);

        if (sTransmog->AddCollectedAppearance(accountId, itemId))
        {
            CharacterDatabase.Execute("INSERT INTO mod_transmog_plus_appearances (account_id, item_template_id) VALUES ({}, {})", accountId, itemId);
            TransmogAddon::SendCollectionUpdated(player, itemId);
            ChatHandler(player->GetSession()).PSendSysMessage("{} {}", Transmog::GetItemLink(itemId, player->GetSession()), Tstr(player->GetSession(), LANG_TRANSMOG_APPEARANCE_ADDED));
        }
    }

// Wearing an item always collects its look (this also covers the gear worn at login).
    void OnPlayerEquip(Player* player, Item* item, uint8, uint8, bool) override
    {
        CollectAppearance(player, item);
    }

// XorWoW: with Transmog.UnlockOnObtain the look is collected as soon as the item enters the bags
// (loot, group roll, quest reward, crafting, vendor).
    void OnPlayerStoreNewItem(Player* player, Item* item, uint32 /*count*/) override
    {
        if (!sTransmog->Enable || !sTransmog->UnlockOnObtain)
            return;

        CollectAppearance(player, item);
    }

// XorWoW: trade, mail and the guild bank hand existing items over through MoveItemToInventory.
    void OnPlayerAfterMoveItemToInventory(Player* player, Item* item, bool /*update*/) override
    {
        if (!sTransmog->Enable || !sTransmog->UnlockOnObtain)
            return;

        CollectAppearance(player, item);
    }

// XorWoW: an item that drops unlocks for everyone shown it, whoever ends up with it:
// every item the player can see in a loot window (corpse, chest, fishing, containers)...
    void OnPlayerBeforeSendLoot(Player* player, ObjectGuid lootGuid, Loot* loot) override
    {
        if (!sTransmog->Enable || !sTransmog->UnlockOnObtain || !loot)
            return;

        for (std::vector<LootItem> const* list : { &loot->items, &loot->quest_items })
            for (LootItem const& lootItem : *list)
                if (!lootItem.is_looted && lootItem.AllowedForPlayer(player, lootGuid))
                    CollectAppearance(player, sObjectMgr->GetItemTemplate(lootItem.itemid));
    }

// ...and every item a group roll window is opened for.
    void OnPlayerLootRollStart(Player* player, uint32 itemId) override
    {
        if (!sTransmog->Enable || !sTransmog->UnlockOnObtain)
            return;

        CollectAppearance(player, sObjectMgr->GetItemTemplate(itemId));
    }

// XorWoW: a tier token has no look of its own, it unlocks the pieces the player's class trades it for
// (all of them when the class has one per spec).
    static void CollectTokenPieces(Player* player, uint32 tokenId)
    {
        auto pieces = sTransmog->tokenPieces.find(tokenId);
        if (pieces == sTransmog->tokenPieces.end())
            return;

        for (uint32 itemId : pieces->second)
        {
            ItemTemplate const* piece = sObjectMgr->GetItemTemplate(itemId);
            if (!piece || !(piece->AllowableClass & player->getClassMask()) || !(piece->AllowableRace & player->getRaceMask()))
                continue;
            if (piece->HasFlag2(ITEM_FLAG2_FACTION_HORDE) && player->GetTeamId() != TEAM_HORDE)
                continue;
            if (piece->HasFlag2(ITEM_FLAG2_FACTION_ALLIANCE) && player->GetTeamId() != TEAM_ALLIANCE)
                continue;

            CollectAppearance(player, piece);
        }
    }

// Clear the visible override while the equipment slot is empty.
    void OnPlayerUnequip(Player* player, Item*) override
    {
        if (!sTransmog->Enable)
            return;

        ObjectGuid guid = player->GetGUID();
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            if (!player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot) && sTransmog->GetSlotAppearance(guid, slot) != 0)
                sTransmog->RefreshSlot(player, slot);
        }
    }

// New armor proficiency can make additional collected tiers valid.
    void OnPlayerLearnSpell(Player* player, uint32 spellId) override
    {
        if (!sTransmog->Enable)
            return;

        if (TransmogRules_IsArmorProficiencySpell(spellId))
            sTransmog->RefreshAllSlots(player);
    }

// Reapply after core visibility updates so the client keeps the transmog display.
    void OnPlayerAfterSetVisibleItemSlot(Player* player, uint8 slot, Item* item) override
    {
        if (!sTransmog->Enable)
            return;

        sTransmog->ApplySlot(player, slot, item);
    }

// XorWoW: the client drops the transmog of repaired items; send it again once the repair went out.
    void OnPlayerBeforeDurabilityRepair(Player* player, ObjectGuid, ObjectGuid, float&, uint8) override
    {
        if (!sTransmog->Enable)
            return;

        sTransmog->ResendVisibleItems(player);
    }

// XorWoW: /roar switches the wings of the Hood of the Malefic between looping and stock.
    void OnPlayerTextEmote(Player* player, uint32 textEmote, uint32, ObjectGuid) override
    {
        if (sTransmog->Enable && textEmote == TEXT_EMOTE_ROAR)
            sTransmog->ToggleWings(player);
    }
};

void AddSC_TransmogPlayerScript()
{
    new TransmogPlayerScript();
}
