// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NetSyncLab : ModuleRules
{
	public NetSyncLab(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"AIModule",
			"StateTreeModule",
			"GameplayStateTreeModule",
			"UMG",
			"Slate"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { });

		PublicIncludePaths.AddRange(new string[] {
			"NetSyncLab",
			"NetSyncLab/Rewind",
			"NetSyncLab/Combat",
			"NetSyncLab/GameMode",
			"NetSyncLab/Variant_Platforming",
			"NetSyncLab/Variant_Platforming/Animation",
			"NetSyncLab/Variant_Combat",
			"NetSyncLab/Variant_Combat/AI",
			"NetSyncLab/Variant_Combat/Animation",
			"NetSyncLab/Variant_Combat/Gameplay",
			"NetSyncLab/Variant_Combat/Interfaces",
			"NetSyncLab/Variant_Combat/UI",
			"NetSyncLab/Variant_SideScrolling",
			"NetSyncLab/Variant_SideScrolling/AI",
			"NetSyncLab/Variant_SideScrolling/Gameplay",
			"NetSyncLab/Variant_SideScrolling/Interfaces",
			"NetSyncLab/Variant_SideScrolling/UI"
		});

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });

		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
