#include "Transmog.h"
#include "ByteBuffer.h"
#include "UpdateFields.h"

class TransmogUnitScript : public UnitScript
{
public:
    TransmogUnitScript() : UnitScript("TransmogUnitScript", true, {
        UNITHOOK_SHOULD_TRACK_VALUES_UPDATE_POS_BY_INDEX,
        UNITHOOK_ON_PATCH_VALUES_UPDATE
    }) { }

// Limit patch tracking to player visible-item fields to avoid unrelated updates.
    bool ShouldTrackValuesUpdatePosByIndex(Unit const* unit, uint8, uint16 index) override
    {
        return unit->IsPlayer() && ((index >= PLAYER_VISIBLE_ITEM_1_ENTRYID && index <= PLAYER_VISIBLE_ITEM_19_ENTRYID && (index & 1)) ||
            IsWeaponEnchantField(index));
    }

// Replace visible-item data in the outgoing update while preserving the packet shape.
    void OnPatchValuesUpdate(Unit const* unit, ByteBuffer& valuesUpdateBuf, BuildValuesCachePosPointers& posPointers, Player* target) override
    {
        if (!unit->IsPlayer())
            return;

        Player const* player = unit->ToPlayer();
        if (!player)
            return;

        // XorWoW: only the player's own client takes part in the post-repair flip.
        bool raw = target == player && sTransmog->IsSendingRawVisible(player->GetGUID());

        for (auto const& pair : posPointers.other)
        {
            if (!pair.second)
                continue;

            uint16 index = pair.first;
            if (IsWeaponEnchantField(index))
            {
                uint8 slot = (index - PLAYER_VISIBLE_ITEM_1_ENCHANTMENT) / 2;
                Item const* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
                uint32 visibleEnchant;
                // Weapons without an illusion keep the value the core put in the update.
                if (sTransmog->Enable && sTransmog->GetIllusionVisibleEnchant(player, slot, item, visibleEnchant))
                    valuesUpdateBuf.put(pair.second, raw ? Transmog::GetRealVisibleEnchant(item) : visibleEnchant);
                continue;
            }

            // Transmog display data is patched through the odd visible-item update fields.
            if (index < PLAYER_VISIBLE_ITEM_1_ENTRYID || index > PLAYER_VISIBLE_ITEM_19_ENTRYID || !(index & 1))
                continue;

            uint8 slot = (index - PLAYER_VISIBLE_ITEM_1_ENTRYID) / 2;
            if (slot >= EQUIPMENT_SLOT_END)
                continue;

            Item const* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            uint32 entry;

            if (sTransmog->Enable && !raw)
                entry = sTransmog->GetVisibleEntryForSlot(player, slot, item);
            else
                entry = item ? item->GetEntry() : 0;

            valuesUpdateBuf.put(pair.second, entry);
        }
    }

private:
// XorWoW: the visible enchantments of the two weapon slots, which illusions replace.
    static bool IsWeaponEnchantField(uint16 index)
    {
        return index == PLAYER_VISIBLE_ITEM_16_ENCHANTMENT || index == PLAYER_VISIBLE_ITEM_17_ENCHANTMENT;
    }
};

void AddSC_TransmogUnitScript()
{
    new TransmogUnitScript();
}
