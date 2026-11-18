// Fill out your copyright notice in the Description page of Project Settings.


#include "SessionSubsystem.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemUtils.h"
#include "OnlineSessionSettings.h"
#include "Online/OnlineSessionNames.h"

// We only want the delegate setup and level path reset to happen once at the very beginning of running the game, so
// we use the initializer list.
USessionSubsystem::USessionSubsystem()
	: CachedTargetLevelPath(TEXT(""))
	, CreateSessionCompleteDelegate(FOnCreateSessionCompleteDelegate::CreateUObject(this, &ThisClass::OnCreateSessionComplete))
	, DestroySessionCompleteDelegate(FOnDestroySessionCompleteDelegate::CreateUObject(this, &ThisClass::OnDestroySessionComplete))
{
}

void USessionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UE_LOG(LogTemp, Warning, TEXT("[SessionSubsystem] Initialize() CALLED successfully on GameInstance collection."));
}

void USessionSubsystem::Deinitialize()
{
	UE_LOG(LogTemp, Warning, TEXT("[SessionSubsystem] Deinitialize() CALLED."));
	Super::Deinitialize();
}

void USessionSubsystem::HostSession(const int32 MaxPublicConnections, const FString& CustomSessionName, const FString& LevelPath)
{
	UE_LOG(LogTemp, Warning, TEXT("[SessionSubsystem] HostSession ENTERED!"));
	
	// Fetching session interface dynamically to avoid holding stale persistent shared pointer
	// references which could persist through PIE when testing.
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (!SessionInterface.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("[SessionSubsystem] CreateSession failed: SessionInterface is invalid."));
		// Telling listeners that session creation was unsuccessful
		OnSessionCreateComplete.Broadcast(false);
		return;
	}
	
	// Caching the level path so that we know where to travel when the session is created
	CachedTargetLevelPath = LevelPath;
	
	// Configuring Session / Lobby parameters
	LastSessionSettings = MakeShareable(new FOnlineSessionSettings());
	LastSessionSettings->bIsLANMatch = false;
	LastSessionSettings->NumPublicConnections = MaxPublicConnections;
	LastSessionSettings->bAllowJoinInProgress = true;
	LastSessionSettings->bAllowJoinViaPresence = true;
	LastSessionSettings->bUsesPresence = true;
	LastSessionSettings->bUseLobbiesIfAvailable = true;
	LastSessionSettings->bShouldAdvertise = true;
	LastSessionSettings->bAllowInvites = true;
	LastSessionSettings->bIsDedicated = false;	// We are using the listen server architecture
	LastSessionSettings->bUsesStats = true;
	LastSessionSettings->bUseLobbiesVoiceChatIfAvailable = true;

	// Setting the level according to the input level path
	LastSessionSettings->Set(
		SETTING_MAPNAME, CachedTargetLevelPath, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	
	// Setting the session name according to input
	LastSessionSettings->Set(
		FName(TEXT("SERVER_NAME")), CustomSessionName, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	
	// Intercepting if an active session exists so we can destroy it first
	FNamedOnlineSession* ExistingSession = SessionInterface->GetNamedSession(NAME_GameSession);
	if (ExistingSession != nullptr && ExistingSession->SessionState != EOnlineSessionState::NoSession)
	{
		UE_LOG(LogTemp, Log, TEXT("[SessionSubsystem] Active session found. Queuing destruction before creating new session..."));
		
		// Keeping level path cached for ServerTravel later when the session destruction is done
		CachedTargetLevelPath = LevelPath;
		
		// The session creation is now queued. The session will be created when the previous is destroyed
		bIsSessionCreationQueued = true; 
		
		DestroyCurrentSession();
		return;
	}
	
	// We are now creating the session
	bIsSessionCreationQueued = false;

	// Clearing out any existing session delegate bindings
	SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegateHandle);

	// Binding to internal session delegate
	CreateSessionCompleteDelegateHandle = 
		SessionInterface->AddOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegate);
	
	const UGameInstance* GameInstance = GetGameInstance();
	const ULocalPlayer* LocalPlayer = IsValid(GameInstance) ? GameInstance->GetFirstGamePlayer() : nullptr;
	FUniqueNetIdRepl PlayerId = IsValid(LocalPlayer) ? LocalPlayer->GetCachedUniqueNetId() : FUniqueNetIdRepl();
	
	// Try cached UniqueNetId first. If invalid, fall back to PreferredUniqueNetId.
	// This is often the case when testing through editor
	if (!PlayerId.IsValid() && IsValid(LocalPlayer))
	{
		PlayerId = LocalPlayer->GetPreferredUniqueNetId();
	}
	
	// Consolidated valid checks
	if (!IsValid(GameInstance) || !IsValid(LocalPlayer) || !PlayerId.IsValid())
	{
		// Clearing out the session delegate binding we just made since session creation failed
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegateHandle);
		
		// Telling listeners session creation failed
		OnSessionCreateComplete.Broadcast(false);
		return;
	}

	// Creating the session based on the settings and the local players net id.
	// Cleaning up if session creation fails
	if (!SessionInterface->CreateSession(*PlayerId.GetUniqueNetId(), NAME_GameSession, *LastSessionSettings))
	{
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegateHandle);
		OnSessionCreateComplete.Broadcast(false);
	}
}

void USessionSubsystem::OnCreateSessionComplete(const FName SessionName, const bool bWasSuccessful)
{
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (SessionInterface.IsValid())
	{
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegateHandle);
	}

	if (!bWasSuccessful)
	{
		UE_LOG(LogTemp, Warning, TEXT("[SessionSubsystem] Failed to create Steam Session."));
		// Telling listeners the session creation failed
		OnSessionCreateComplete.Broadcast(false);
		return;
	}
	
	UE_LOG(LogTemp, Log, TEXT("[SessionSubsystem] Steam Session '%s' created successfully. Traveling to listen level"), *SessionName.ToString());

	// Telling listeners the session has been successfully created
	OnSessionCreateComplete.Broadcast(true);

	// Traveling host into level with ?listen parameter appended to the level path due to
	// using the listen server architecture.
	UWorld* World = GetWorld();
	if (IsValid(World) && !CachedTargetLevelPath.IsEmpty())
	{
		// ?listen opens the level as a listen server
		const FString TravelURL = CachedTargetLevelPath + TEXT("?listen");
		World->ServerTravel(TravelURL, true, false);
	}
}

void USessionSubsystem::DestroyCurrentSession()
{
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (!SessionInterface.IsValid()) return;

	// Clearing previous destruction delegate handle before setting a new one
	SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegateHandle);
	DestroySessionCompleteDelegateHandle =
		SessionInterface->AddOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegate);

	// Destroying the current session
	if (!SessionInterface->DestroySession(NAME_GameSession))
	{
		// If destruction fails, clearing the delegate we just set
		SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegateHandle);
	}
}

void USessionSubsystem::OnDestroySessionComplete(const FName SessionName, const bool bWasSuccessful)
{
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (SessionInterface.IsValid())
	{
		// Clearing delegate when the session destruction is successful
		SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegateHandle);
	}
	
	// Telling listeners the session has been successfully destroyed
	OnSessionDestroyComplete.Broadcast(bWasSuccessful);

	if (!bWasSuccessful)
	{
		UE_LOG(LogTemp, Warning, TEXT("[SessionSubsystem] Failed to destroy session."));
		bIsSessionCreationQueued = false;
		return;
	}
	
	UE_LOG(LogTemp, Log, TEXT("[SessionSubsystem] Previous session successfully destroyed. Safe to create a new one."));
		
	if (bIsSessionCreationQueued && LastSessionSettings.IsValid())
	{
		bIsSessionCreationQueued = false;
		UE_LOG(LogTemp, Log, TEXT("[SessionSubsystem] Executing pending back to back session creation."));

		// Extracting parameters back from LastSessionSettings to pass them along
		const int32 MaxConnections = LastSessionSettings->NumPublicConnections;
		
		FString ServerName;
		LastSessionSettings->Get(FName(TEXT("SERVER_NAME")), ServerName);

		HostSession(MaxConnections, ServerName, CachedTargetLevelPath);
	}
}