local Transmog = _G.Transmog

-- XorWoW: weapon illusions. The small button under each weapon slot lists enchantment glows to show
-- instead of the weapon's own; the real enchantment is not touched.

-- Must stay in sync with NO_GLOW_ILLUSION in mod-transmog-plus/src/Transmog.h.
Transmog.NO_GLOW_ILLUSION = 65535

-- Names for the enchantments offered by mod-transmog-plus/src/TransmogIllusions.cpp.
local illusionNames = {
    [0] = "The weapon's own effect",
    [65535] = "No effect",
    [803] = "Fiery Weapon",
    [1894] = "Icy Chill",
    [1900] = "Crusader",
    [1898] = "Lifestealing",
    [1899] = "Unholy Weapon",
    [1896] = "Superior Impact",
    [1897] = "Superior Striking",
    [943] = "Striking",
    [1904] = "Major Intellect",
    [3846] = "Major Healing",
    [249] = "Beastslayer",
    [2564] = "Agility",
    [2668] = "Potency",
    [2673] = "Mongoose",
    [2667] = "Savagery",
    [2672] = "Soulfrost",
    [2671] = "Sunfire",
    [2669] = "Major Spellpower",
    [2674] = "Spellsurge",
    [3225] = "Executioner",
    [3273] = "Deathfrost",
    [3093] = "Consecrated Weapon",
    [3370] = "Rune of Razorice",
    [26] = "Frost Oil",
    [7] = "Deadly Poison",
    [5] = "Flametongue Weapon",
    [2] = "Frostbrand Weapon",
    [283] = "Windfury Weapon",
    [29] = "Rockbiter Weapon",
    [2506] = "Elemental Sharpening Stone",
    [1606] = "Greater Potency",
    [3789] = "Berserking",
    [3870] = "Blood Draining",
    [3869] = "Blade Ward",
    [3854] = "Greater Spellpower (Staff)",
    [3855] = "Spellpower (Staff)",
}

local illusionSlots = { [16] = "MainHandSlot", [17] = "SecondaryHandSlot" }

local weaponInvTypes = {
    INVTYPE_WEAPON = true,
    INVTYPE_2HWEAPON = true,
    INVTYPE_WEAPONMAINHAND = true,
    INVTYPE_WEAPONOFFHAND = true,
}

-- Slot -> enchantment id, 0 = the weapon's own effect.
Transmog.illusionFromServer = { [16] = 0, [17] = 0 }
Transmog.illusionToServer = { [16] = 0, [17] = 0 }
Transmog.illusionList = {}
Transmog.illusionMode = false
transmogOutfitIllusions = {}

local buttons = {}

local function IllusionName(enchantId)
    return illusionNames[enchantId] or ("Enchantment " .. enchantId)
end

-- Whether the slot holds a weapon that can show an illusion (not a shield or held item).
function Transmog:SlotTakesIllusion(slot)
    local link = illusionSlots[slot] and GetInventoryItemLink("player", slot)
    if not link then
        return false
    end
    local _, _, _, _, _, _, _, _, invType = GetItemInfo(link)
    return weaponInvTypes[invType] or false
end

-- Slot -> enchantment id for every change not applied yet.
function Transmog:PendingIllusions()
    local pending = {}
    for slot in pairs(illusionSlots) do
        if self.illusionToServer[slot] ~= self.illusionFromServer[slot] then
            pending[slot] = self.illusionToServer[slot]
        end
    end
    return pending
end

function Transmog:RevertIllusions()
    for slot in pairs(illusionSlots) do
        self.illusionToServer[slot] = self.illusionFromServer[slot]
    end
    self:UpdateIllusionButtons()
end

-- Entries for the appearance grid, shaped like the item ones.
function Transmog:IllusionEntries()
    local entries = {
        { id = 0, name = IllusionName(0), quality = 1, reset = true },
        { id = self.NO_GLOW_ILLUSION, name = IllusionName(self.NO_GLOW_ILLUSION), quality = 1 },
    }
    for _, enchantId in ipairs(self.illusionList) do
        table.insert(entries, { id = enchantId, name = IllusionName(enchantId), quality = 1 })
    end
    return entries
end

-- Item to try on for a slot: weapons become a link carrying the glow to preview.
function Transmog:IllusionPreviewLink(slot, itemId, enchantId)
    if not self:SlotTakesIllusion(slot) then
        return itemId
    end

    enchantId = enchantId or self.illusionToServer[slot]
    if enchantId == 0 then
        enchantId = tonumber(string.match(GetInventoryItemLink("player", slot), "item:%d+:(%d+)")) or 0
    elseif enchantId == self.NO_GLOW_ILLUSION then
        enchantId = 0
    end

    local name = GetItemInfo(itemId) or "Weapon"
    return "|cffffffff|Hitem:" .. itemId .. ":" .. enchantId .. ":0:0:0:0:0:0:" .. UnitLevel("player") .. "|h[" .. name .. "]|h|r"
end

local function SetPendingIllusion(slot, enchantId)
    Transmog.illusionToServer[slot] = enchantId
    Transmog:UpdateSlotGlow(illusionSlots[slot], slot)
    Transmog:UpdateIllusionButtons()
end

-- Previews the glow clicked in the grid on the selected weapon slot.
function Transmog:TryIllusion(enchantId)
    local slot = self.currentTransmogSlot
    if not illusionSlots[slot] then
        return
    end

    SetPendingIllusion(slot, enchantId)

    for itemIndex, data in ipairs(self.ItemButtons) do
        local texture = data.id == enchantId and "item_bg_selected" or "item_bg_normal"
        getglobal("TransmogLook" .. itemIndex .. "Button"):SetNormalTexture("Interface\\AddOns\\Transmog\\assets\\" .. texture)
    end

    self:RefreshPreviewModel()
    self:calculateCost()
    self:EnableOutfitSaveButton()
end

local function ButtonOnEnter(self)
    FashionTooltip:SetOwner(self, "ANCHOR_RIGHT")
    FashionTooltip:AddLine("Enchantment effect", 1, 1, 1)
    FashionTooltip:AddLine(IllusionName(Transmog.illusionToServer[self.slot]), 0.96, 0.44, 0.96)
    FashionTooltip:AddLine("Click to choose how this weapon glows.")
    if Transmog.illusionToServer[self.slot] ~= 0 then
        FashionTooltip:AddLine("Right-Click to revert")
    end
    FashionTooltip:Show()
end

local function ButtonOnClick(self, mouseButton)
    if mouseButton == "RightButton" then
        SetPendingIllusion(self.slot, 0)
        Transmog:RefreshPreviewModel()
        Transmog:calculateCost()
        Transmog:EnableOutfitSaveButton()
        if Transmog.illusionMode and Transmog.currentTransmogSlot == self.slot then
            Transmog:renderAvailableTransmogs(self.slot, Transmog.currentTransmogItemClass)
        end
        ButtonOnEnter(self)
    else
        selectTransmogSlot(self.slot, illusionSlots[self.slot], true)
    end
end

local function GetIllusionButton(slot)
    if buttons[slot] then
        return buttons[slot]
    end

    local anchor = getglobal(illusionSlots[slot])
    local button = CreateFrame("Button", "Transmog" .. illusionSlots[slot] .. "Illusion", anchor)
    button.slot = slot
    button:SetWidth(16)
    button:SetHeight(16)
    button:SetPoint("TOP", anchor, "BOTTOM", -3, 0)
    button:SetFrameLevel(anchor:GetFrameLevel() + 5)
    button:RegisterForClicks("LeftButtonUp", "RightButtonUp")
    button:SetNormalTexture("Interface\\Icons\\Trade_Engraving")
    button:SetHighlightTexture("Interface\\Buttons\\ButtonHilight-Square", "ADD")
    button:SetScript("OnEnter", ButtonOnEnter)
    button:SetScript("OnLeave", function() FashionTooltip:Hide() end)
    button:SetScript("OnClick", ButtonOnClick)

    buttons[slot] = button
    return button
end

-- The button is there for weapons only, and in color while an illusion is chosen.
function Transmog:UpdateIllusionButtons()
    for slot in pairs(illusionSlots) do
        local button = GetIllusionButton(slot)
        if #self.illusionList > 0 and self:SlotTakesIllusion(slot) then
            SetDesaturation(button:GetNormalTexture(), self.illusionToServer[slot] == 0)
            button:Show()
        else
            button:Hide()
        end
    end
end

function Transmog:SaveOutfitIllusions(outfit)
    transmogOutfitIllusions[outfit] = { [16] = self.illusionToServer[16], [17] = self.illusionToServer[17] }
end

-- Outfits saved before illusions existed leave the glows alone.
function Transmog:LoadOutfitIllusions(outfit)
    local saved = transmogOutfitIllusions[outfit]
    if not saved then
        return
    end

    local offered = { [0] = true, [self.NO_GLOW_ILLUSION] = true }
    for _, enchantId in ipairs(self.illusionList) do
        offered[enchantId] = true
    end

    for slot in pairs(illusionSlots) do
        if offered[saved[slot]] and self:SlotTakesIllusion(slot) then
            SetPendingIllusion(slot, saved[slot])
        end
    end
    self:RefreshPreviewModel()
end

-- Handles the server's illusion messages; returns true when the message was one.
function Transmog:HandleIllusionMessage(message)
    local list = string.match(message, "^IllusionList(.*)$")
    if list then
        self.illusionList = {}
        for enchantId in string.gmatch(list, "%d+") do
            table.insert(self.illusionList, tonumber(enchantId))
        end
        return true
    end

    local status = string.match(message, "^IllusionStatus:(.*)$")
    if status then
        for serverSlot, enchantId in string.gmatch(status, "(%d+),(%d+)") do
            local slot = tonumber(serverSlot) + 1
            self.illusionFromServer[slot] = tonumber(enchantId)
            self.illusionToServer[slot] = tonumber(enchantId)
        end
        self:UpdateIllusionButtons()
        self:RefreshPendingGlows()
        return true
    end

    local success, result = string.match(message, "^ApplyIllusionResult:(%d):?(.*)$")
    if success then
        local slot, enchantId = string.match(result, "(%d+),(%d+)")
        if success == "1" and slot then
            slot = tonumber(slot) + 1
            self.illusionFromServer[slot] = tonumber(enchantId)
            self.illusionToServer[slot] = tonumber(enchantId)
            self:RefreshPendingGlows()
            self:FinishPendingApply()
        else
            -- Refused (weapon swapped, money spent meanwhile): show what the server has.
            self:aSend("GetTransmogStatus")
        end
        return true
    end

    return false
end
