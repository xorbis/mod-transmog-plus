#include "Transmog.h"
#include "DBCStores.h"
#include "Log.h"
#include "QuestDef.h"

// XorWoW: tier tokens. A token is an epic misc item for some classes only that a vendor or a quest turns
// into class-locked gear (tier 2.5 and Zul'Gurub by quest, tier 4 and later at a vendor).
namespace
{
    bool IsClassLocked(ItemTemplate const* proto)
    {
        uint32 classes = proto->AllowableClass & CLASSMASK_ALL_PLAYABLE;
        return classes && classes != CLASSMASK_ALL_PLAYABLE;
    }

    bool IsTierToken(ItemTemplate const* proto)
    {
        return proto && proto->Class == ITEM_CLASS_MISC && proto->SubClass == ITEM_SUBCLASS_JUNK &&
            proto->Quality == ITEM_QUALITY_EPIC && IsClassLocked(proto);
    }

    // Outland vendors also trade the tokens for arena and honor gear: resilience tells it from the tier pieces.
    bool IsTierPiece(ItemTemplate const* proto)
    {
        if (!proto || (proto->Class != ITEM_CLASS_ARMOR && proto->Class != ITEM_CLASS_WEAPON) ||
            proto->InventoryType == INVTYPE_NON_EQUIP || !IsClassLocked(proto) || TransmogRules_CanNeverTransmog(proto))
            return false;

        for (uint32 i = 0; i < proto->StatsCount; ++i)
            if (proto->ItemStat[i].ItemStatType == ITEM_MOD_RESILIENCE_RATING)
                return false;

        return true;
    }
}

void Transmog::LoadTokenPieces()
{
    tokenPieces.clear();

    auto add = [this](uint32 tokenId, uint32 pieceId)
    {
        if (tokenId && pieceId && IsTierToken(sObjectMgr->GetItemTemplate(tokenId)) &&
            IsTierPiece(sObjectMgr->GetItemTemplate(pieceId)))
            tokenPieces[tokenId].insert(pieceId);
    };

    if (QueryResult result = WorldDatabase.Query("SELECT DISTINCT item, ExtendedCost FROM npc_vendor WHERE item > 0 AND ExtendedCost > 0"))
    {
        do
        {
            ItemExtendedCostEntry const* cost = sItemExtendedCostStore.LookupEntry((*result)[1].Get<uint32>());
            if (!cost)
                continue;

            // Pieces that also cost another item (an upgrade of an older piece) don't come from the token alone.
            uint32 tokenId = 0;
            uint32 required = 0;
            for (uint32 itemId : cost->reqitem)
                if (itemId)
                {
                    tokenId = itemId;
                    ++required;
                }

            if (required == 1)
                add(tokenId, uint32((*result)[0].Get<int32>()));
        } while (result->NextRow());
    }

    for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
        for (uint32 tokenId : quest->RequiredItemId)
        {
            if (!tokenId)
                continue;
            for (uint32 pieceId : quest->RewardItemId)
                add(tokenId, pieceId);
            for (uint32 pieceId : quest->RewardChoiceItemId)
                add(tokenId, pieceId);
        }

    LOG_INFO("server.loading", ">> Transmog: {} tier tokens unlock their pieces", tokenPieces.size());
}
