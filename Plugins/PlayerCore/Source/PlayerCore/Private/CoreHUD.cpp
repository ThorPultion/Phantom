// Fill out your copyright notice in the Description page of Project Settings.


#include "CoreHUD.h"
#include "CoreUserWidget.h"

void ACoreHUD::InitUI()
{
	// Gameplay HUD init
	// Only spawning if we have a class and havent spawned it yet
	if (HUDClass && !IsValid(HUDWidget))
	{
		// Creating the widget and storing a reference
		HUDWidget = CreateWidget<UCoreUserWidget>(GetWorld(), HUDClass);

		if (IsValid(HUDWidget))
		{
			HUDWidget->AddToViewport();
		}
	}
	
	// Menu UI init
	if (MenuClass && !IsValid(MenuWidget))
	{
		MenuWidget = CreateWidget<UCoreUserWidget>(GetWorld(), MenuClass);

		if (IsValid(MenuWidget))
		{
			MenuWidget->AddToViewport();
			
			if (!bStartMenuAsCollapsed) MenuWidget->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}

void ACoreHUD::DestroyHUD()
{
	// Only destroying gameplay HUD
	if (IsValid(HUDWidget))
	{
		HUDWidget->RemoveFromParent();
		HUDWidget = nullptr;
	}
}