CREATE TABLE IF NOT EXISTS `mod_transmog_plus_illusions` (
    `Owner` int(10) unsigned NOT NULL,
    `Slot` tinyint(3) unsigned NOT NULL,
    `Enchant` int(10) unsigned NOT NULL COMMENT 'SpellItemEnchantment id whose glow is shown, 65535 = no glow',
    PRIMARY KEY (`Owner`, `Slot`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
