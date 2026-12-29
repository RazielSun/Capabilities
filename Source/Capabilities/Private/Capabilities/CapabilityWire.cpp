// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
// Wire format of a crumb batch (the only RPC parameter that carries crumbs) and its size accounting.

#include "Capabilities/CapabilityTypes.h"

#include "HAL/IConsoleManager.h"
#include "Serialization/BitWriter.h"
#include "UObject/CoreNet.h"
#include "UObject/UnrealNames.h"
#include "UObject/UnrealType.h"

#include <atomic>

namespace CapabilityWireCVars
{
	int32 MaxWireNames = 4096;
	FAutoConsoleVariableRef CVarMaxWireNames(TEXT("capabilities.Net.MaxWireNames"), MaxWireNames,
		TEXT("New names (event names, block keys) crumb batches may create in this process; names it already has always resolve. Bounds what a client can add to the name table."));
	std::atomic<int32> CreatedNames{0};
	std::atomic<double> RefusalLogTime{-1.0e9};
}

namespace CapabilityWire
{
	FName ResolveName(FStringView Plain, int32 Number, bool& bOutRefused)
	{
		bOutRefused = false;
		if (Plain.IsEmpty())
		{
			return NAME_None;
		}
		// A lookup splits a numeric suffix ("Key_7" = "Key" + 8) and an unknown base comes back as None *with* that number,
		// which IsNone() does not call None: test the string entry itself.
		const FName Found(Plain.Len(), Plain.GetData(), FNAME_Find);
		if (!Found.GetComparisonIndex().IsNone())
		{
			return Number != 0 ? FName(Found, Number) : Found;
		}
		if (CapabilityWireCVars::CreatedNames.load() >= CapabilityWireCVars::MaxWireNames)
		{
			bOutRefused = true;
			const double Now = FPlatformTime::Seconds();
			if (Now - CapabilityWireCVars::RefusalLogTime.load() > 10.0)
			{
				CapabilityWireCVars::RefusalLogTime = Now;
				UE_LOG(LogCapabilities, Warning, TEXT("Crumb wire name budget (capabilities.Net.MaxWireNames=%d) used up: crumbs with new names are refused from now on."),
					CapabilityWireCVars::MaxWireNames);
			}
			return NAME_None;
		}
		++CapabilityWireCVars::CreatedNames;
		return FName(Plain.Len(), Plain.GetData(), Number);
	}

	int32 GetCreatedNames()
	{
		return CapabilityWireCVars::CreatedNames.load();
	}

	/** Control times travel as signed offsets from the batch's first crumb, in these units (0.1 ms). */
	constexpr double TimeUnitsPerSecond = 10000.0;
	constexpr int32 ObjectReferenceBits = 16; // a net GUID once exported (size accounting only)

	uint32 ZigZag(int64 Value)
	{
		const int64 Clamped = FMath::Clamp<int64>(Value, MIN_int32, MAX_int32); // offsets beyond ~59 h saturate
		return static_cast<uint32>((static_cast<uint64>(Clamped) << 1) ^ static_cast<uint64>(Clamped >> 63));
	}
	int64 UnZigZag(uint32 Value) { return static_cast<int64>(Value >> 1) ^ -static_cast<int64>(Value & 1); }
	uint64 ZigZag64(int64 Value) { return (static_cast<uint64>(Value) << 1) ^ static_cast<uint64>(Value >> 63); }
	int64 UnZigZag64(uint64 Value) { return static_cast<int64>(Value >> 1) ^ -static_cast<int64>(Value & 1); }

	bool IsCapabilityKind(ECapabilityCrumbKind Kind)
	{
		return Kind == ECapabilityCrumbKind::Activate || Kind == ECapabilityCrumbKind::Deactivate || Kind == ECapabilityCrumbKind::Event;
	}

	/**
	 * An FName in a few bytes: hardcoded engine names by index; other names as a packed length, 8-bit characters (16-bit
	 * for non-ANSI names) and a packed number (UPackageMap::StaticSerializeName spends 4 + 4 bytes on length and number).
	 * Reading never creates a name outside the wire budget (ResolveName).
	 */
	void SerializeName(FArchive& Ar, FName& Name, bool& bOutRefused)
	{
		bOutRefused = false;
		const EName* Hardcoded = Ar.IsSaving() ? Name.ToEName() : nullptr;
		uint8 bHardcoded = (Hardcoded && ShouldReplicateAsInteger(*Hardcoded, Name)) ? 1 : 0;
		Ar.SerializeBits(&bHardcoded, 1);
		if (bHardcoded)
		{
			uint32 Index = Hardcoded ? static_cast<uint32>(*Hardcoded) : 0;
			Ar.SerializeIntPacked(Index);
			if (Ar.IsLoading())
			{
				if (Index < static_cast<uint32>(EName::MaxHardcodedNameIndex))
				{
					Name = FName(static_cast<EName>(Index));
				}
				else
				{
					Ar.SetError();
				}
			}
			return;
		}
		uint8 bAnsi = 1;
		FString Plain;
		if (Ar.IsSaving())
		{
			Plain = Name.GetPlainNameString();
			if (!ensureMsgf(Plain.Len() <= MaxNameLength, TEXT("Crumb name '%s' is longer than %d characters; it is cut."), *Plain, MaxNameLength))
			{
				Plain.LeftInline(MaxNameLength);
			}
			for (const TCHAR Char : Plain)
			{
				bAnsi &= (Char > 0 && Char < 128) ? 1 : 0;
			}
		}
		Ar.SerializeBits(&bAnsi, 1);
		uint32 Length = Plain.Len();
		Ar.SerializeIntPacked(Length);
		if (Ar.IsLoading() && (Length > static_cast<uint32>(MaxNameLength) || Length == 0))
		{
			Ar.SetError();
			return;
		}
		TArray<TCHAR, TInlineAllocator<64>> Chars;
		Chars.SetNumZeroed(Length);
		for (uint32 Index = 0; Index < Length; ++Index)
		{
			if (bAnsi)
			{
				uint8 Char = Ar.IsSaving() ? static_cast<uint8>(Plain[Index]) : 0;
				Ar << Char;
				Chars[Index] = (Char > 0 && Char < 128) ? static_cast<TCHAR>(Char) : TEXT('?');
			}
			else
			{
				uint16 Char = Ar.IsSaving() ? static_cast<uint16>(Plain[Index]) : 0;
				Ar << Char;
				Chars[Index] = Char ? static_cast<TCHAR>(Char) : TEXT('?');
			}
		}
		uint32 Number = Ar.IsSaving() ? static_cast<uint32>(Name.GetNumber()) : 0;
		Ar.SerializeIntPacked(Number);
		if (Ar.IsLoading() && !Ar.IsError())
		{
			Name = ResolveName(FStringView(Chars.GetData(), static_cast<int32>(Length)), static_cast<int32>(Number), bOutRefused);
		}
	}

	/** Properties of a struct the way RepLayout writes them for a payload (in order, no handles). Size only. */
	int32 MeasureStructBits(const UStruct* Struct, const uint8* Memory)
	{
		if (const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(Struct); ScriptStruct && (ScriptStruct->StructFlags & STRUCT_NetSerializeNative))
		{
			FBitWriter Writer(0, true);
			bool bOk = true;
			ScriptStruct->GetCppStructOps()->NetSerialize(Writer, nullptr, bOk, const_cast<uint8*>(Memory));
			return static_cast<int32>(Writer.GetNumBits());
		}
		int32 Bits = 0;
		auto MeasureValue = [&Bits](const FProperty* Property, const uint8* Data) {
			if (Property->IsA<FObjectPropertyBase>() || Property->IsA<FInterfaceProperty>())
			{
				Bits += ObjectReferenceBits;
			}
			else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				Bits += MeasureStructBits(StructProperty->Struct, Data);
			}
			else
			{
				FBitWriter Writer(0, true);
				Property->NetSerializeItem(Writer, nullptr, const_cast<uint8*>(Data));
				Bits += static_cast<int32>(Writer.GetNumBits());
			}
		};
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			const FProperty* Property = *It;
			if (Property->PropertyFlags & CPF_RepSkip)
			{
				continue;
			}
			for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
			{
				const uint8* Data = Property->ContainerPtrToValuePtr<uint8>(Memory, Index);
				if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
				{
					FScriptArrayHelper Array(ArrayProperty, Data);
					Bits += 16;
					for (int32 Element = 0; Element < Array.Num(); ++Element)
					{
						MeasureValue(ArrayProperty->Inner, Array.GetRawPtr(Element));
					}
				}
				else
				{
					MeasureValue(Property, Data);
				}
			}
		}
		return Bits;
	}

	/**
	 * Batch layout: epoch (16), format version (3), composition hash (16), indexed (1), prev seq (packed), count (packed), base time (packed
	 * 0.1 ms units, when not empty), then per crumb: seq (1 bit when it follows the previous one, else packed), kind (3),
	 * field flags (3), capability (packed table index when indexed, else the 32-bit id; capability kinds only), time
	 * offset (zig-zag packed, 0.1 ms), name (batch-local back reference or compact string), tag (engine), payload
	 * (engine). MeasurePayloadBits non-null: size accounting, payloads are measured instead of written.
	 */
	bool SerializeBatch(FCapabilityCrumbBatch& Batch, FArchive& Ar, UPackageMap* Map, bool& bOutSuccess, int32* MeasurePayloadBits)
	{
		bOutSuccess = true;
		Ar << Batch.Epoch;
		uint8 FormatVersion = Version;
		Ar.SerializeBits(&FormatVersion, VersionBits);
		if (Ar.IsLoading() && FormatVersion != Version && !Ar.IsError())
		{
			UE_LOG(LogCapabilities, Error, TEXT("Crumb batch of wire version %u, this build reads %u: the other machine runs another Capabilities version."),
				FormatVersion, Version);
			Ar.SetError();
			bOutSuccess = false;
			return false;
		}
		Ar << Batch.CompositionHash;
		uint8 bIndexed = Batch.bIndexed ? 1 : 0;
		Ar.SerializeBits(&bIndexed, 1);
		Batch.bIndexed = bIndexed != 0;
		Ar.SerializeIntPacked(Batch.PrevSeq);
		uint32 Num = Batch.Crumbs.Num();
		Ar.SerializeIntPacked(Num);
		if (Ar.IsLoading())
		{
			if (Num > 4096)
			{
				Ar.SetError();
				bOutSuccess = false;
				return false;
			}
			Batch.Crumbs.Reset();
			Batch.Crumbs.SetNum(Num);
		}
		if (Num == 0)
		{
			return true;
		}
		// Base time on the same 0.1 ms grid, packed: about 5 bytes for a machine up for days instead of a double's 8.
		uint64 BaseUnits = Ar.IsSaving() ? ZigZag64(FMath::RoundToInt64(Batch.Crumbs[0].ControlTime * TimeUnitsPerSecond)) : 0;
		Ar.SerializeIntPacked64(BaseUnits);
		const double BaseTime = static_cast<double>(UnZigZag64(BaseUnits)) / TimeUnitsPerSecond;

		TArray<FName, TInlineAllocator<8>> Names;
		TArray<bool, TInlineAllocator<8>> NamesRefused;
		uint32 LastSeq = Batch.PrevSeq;
		for (FCapabilityCrumb& Crumb : Batch.Crumbs)
		{
			uint8 bNext = Ar.IsSaving() ? (Crumb.Seq == LastSeq + 1) : 0;
			Ar.SerializeBits(&bNext, 1);
			if (bNext)
			{
				Crumb.Seq = LastSeq + 1;
			}
			else
			{
				Ar.SerializeIntPacked(Crumb.Seq);
			}
			LastSeq = Crumb.Seq;

			uint8 KindBits = static_cast<uint8>(Crumb.Kind);
			Ar.SerializeBits(&KindBits, 3);
			uint8 Flags = Ar.IsSaving() ? ((Crumb.Name.IsNone() ? 0 : 1) | (Crumb.Tag.IsValid() ? 2 : 0) | (Crumb.Payload.IsValid() ? 4 : 0)) : 0;
			Ar.SerializeBits(&Flags, 3);
			if (Ar.IsLoading())
			{
				if (KindBits > CapabilityCrumbKindMax)
				{
					Ar.SetError();
					bOutSuccess = false;
					return false;
				}
				Crumb.Kind = static_cast<ECapabilityCrumbKind>(KindBits);
			}

			if (IsCapabilityKind(Crumb.Kind) && Batch.bIndexed)
			{
				uint32 Index = Crumb.WireIndex;
				Ar.SerializeIntPacked(Index);
				if (Ar.IsLoading())
				{
					Crumb.WireIndex = static_cast<uint16>(FMath::Min<uint32>(Index, MAX_uint16));
					Crumb.CapabilityId = 0; // resolved by the receiving component
				}
			}
			else if (IsCapabilityKind(Crumb.Kind))
			{
				Ar << Crumb.CapabilityId;
			}
			else if (Ar.IsLoading())
			{
				Crumb.CapabilityId = 0;
				Crumb.WireIndex = 0;
			}

			uint32 TimeBits = Ar.IsSaving() ? ZigZag(FMath::RoundToInt64((Crumb.ControlTime - BaseTime) * TimeUnitsPerSecond)) : 0;
			Ar.SerializeIntPacked(TimeBits);
			if (Ar.IsLoading())
			{
				Crumb.ControlTime = BaseTime + static_cast<double>(UnZigZag(TimeBits)) / TimeUnitsPerSecond;
			}

			if (Flags & 1)
			{
				int32 Known = Ar.IsSaving() ? Names.IndexOfByKey(Crumb.Name) : INDEX_NONE;
				uint8 bKnown = Known != INDEX_NONE;
				Ar.SerializeBits(&bKnown, 1);
				if (bKnown)
				{
					uint32 Index = static_cast<uint32>(Known);
					Ar.SerializeIntPacked(Index);
					if (Ar.IsLoading())
					{
						if (!Names.IsValidIndex(static_cast<int32>(Index)))
						{
							Ar.SetError();
							bOutSuccess = false;
							return false;
						}
						Crumb.Name = Names[Index];
						Crumb.bWireNameRefused = NamesRefused[Index];
					}
				}
				else
				{
					bool bRefused = false;
					SerializeName(Ar, Crumb.Name, bRefused);
					Names.Add(Crumb.Name);
					NamesRefused.Add(bRefused);
					if (Ar.IsLoading())
					{
						Crumb.bWireNameRefused = bRefused;
					}
				}
			}
			else if (Ar.IsLoading())
			{
				Crumb.Name = NAME_None;
				Crumb.bWireNameRefused = false;
			}

			if (Flags & 2)
			{
				bool bTagOk = true;
				Crumb.Tag.NetSerialize(Ar, Map, bTagOk);
				bOutSuccess &= bTagOk;
			}
			else if (Ar.IsLoading())
			{
				Crumb.Tag = FGameplayTag();
			}

			if (Flags & 4)
			{
				if (MeasurePayloadBits)
				{
					*MeasurePayloadBits += FCapabilityCrumbBatch::MeasurePayloadBits(Crumb.Payload);
				}
				else
				{
					bool bPayloadOk = true;
					Crumb.Payload.NetSerialize(Ar, Map, bPayloadOk);
					bOutSuccess &= bPayloadOk;
				}
			}
			else if (Ar.IsLoading())
			{
				Crumb.Payload.Reset();
			}
			if (Ar.IsError())
			{
				bOutSuccess = false;
				return false;
			}
		}
		return true;
	}
}

bool FCapabilityCrumbBatch::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	return CapabilityWire::SerializeBatch(*this, Ar, Map, bOutSuccess, nullptr);
}

int32 FCapabilityCrumbBatch::MeasurePayloadBits(const FInstancedStruct& Payload)
{
	// FInstancedStruct::NetSerialize: a valid bit, the struct type (object reference), then the properties.
	if (!Payload.IsValid())
	{
		return 1;
	}
	return 1 + CapabilityWire::ObjectReferenceBits + CapabilityWire::MeasureStructBits(Payload.GetScriptStruct(), Payload.GetMemory());
}

int32 FCapabilityCrumbBatch::MeasureWireBits() const
{
	FBitWriter Writer(0, true);
	bool bOk = true;
	int32 PayloadBits = 0;
	CapabilityWire::SerializeBatch(const_cast<FCapabilityCrumbBatch&>(*this), Writer, nullptr, bOk, &PayloadBits);
	return static_cast<int32>(Writer.GetNumBits()) + PayloadBits;
}
