-- FCBots update 2026-12-01: bot_templates gets its own key.
-- Player bots have no creature entry, so `entry` (world.creature_template) is replaced by template_id.
-- bot_names is not in the base schema, so nothing is dropped for it here.
-- Safe on an empty fcbots database. Run after sql/base/fcbots_database.sql.

DROP TABLE IF EXISTS `bot_templates`;

CREATE TABLE `bot_templates` (
  `template_id` int unsigned NOT NULL AUTO_INCREMENT COMMENT 'FCBots template key (not a creature entry)',
  `bot_class` tinyint unsigned NOT NULL COMMENT 'ChrClasses ID, 1-13',
  `bot_race` tinyint unsigned NOT NULL COMMENT 'ChrRaces ID',
  `companion_spell` int NOT NULL DEFAULT 0,
  `chatter_type` tinyint unsigned NOT NULL DEFAULT 0,
  `gender` tinyint unsigned NOT NULL DEFAULT 2 COMMENT '0 male, 1 female, 2 unknown',
  `pet_source` int NOT NULL DEFAULT 0,
  `spec_id` tinyint unsigned NOT NULL DEFAULT 0 COMMENT '0 none, 1 Arms, 2 Fury, 3 Protection (Warrior, Talents.h Spec)',
  `hero_tree_id` tinyint unsigned NOT NULL DEFAULT 0 COMMENT '0 none, 1 Colossus, 2 Slayer, 3 Mountain Thane (Talents.h HeroTree)',
  PRIMARY KEY (`template_id`),
  KEY `idx_class_race` (`bot_class`, `bot_race`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='FCBots bot template definitions';
