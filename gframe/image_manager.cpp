#include "image_manager.h"
#include "resource_manager.h"
#include "image_utility.h"
#include "game.h"
#include <chrono>

namespace ygo {

ImageManager imageManager;

bool ImageManager::Initial() {
	for(int i = 0; i < 2; ++i) {
		tCover[i] = nullptr;
		tButtonFacedown[i] = nullptr;
		tButtonFacedownDefense[i] = nullptr;
	}
	tUnknown = nullptr;
	tUnknownFit = nullptr;
	tUnknownThumb = nullptr;
	tBigPicture = nullptr;
	tLoading = nullptr;
	tAct = driver->getTexture("textures/act.png");
	tAttack = driver->getTexture("textures/attack.png");
	tChain = driver->getTexture("textures/chain.png");
	tNegated = driver->getTexture("textures/negated.png");
	tNumber = driver->getTexture("textures/number.png");
	tLPBar = driver->getTexture("textures/lp.png");
	tLPFrame = driver->getTexture("textures/lpf.png");
	tMask = driver->getTexture("textures/mask.png");
	tEquip = driver->getTexture("textures/equip.png");
	tTarget = driver->getTexture("textures/target.png");
	tChainTarget = driver->getTexture("textures/chaintarget.png");
	tLim = driver->getTexture("textures/lim.png");
	tOT = driver->getTexture("textures/ot.png");
	tHand[0] = driver->getTexture("textures/f1.jpg");
	tHand[1] = driver->getTexture("textures/f2.jpg");
	tHand[2] = driver->getTexture("textures/f3.jpg");
	tBackGround = nullptr;
	tBackGround_menu = nullptr;
	tBackGround_deck = nullptr;
	tField[0] = driver->getTexture("textures/field2.png");
	tFieldTransparent[0] = driver->getTexture("textures/field-transparent2.png");
	tField[1] = driver->getTexture("textures/field3.png");
	tFieldTransparent[1] = driver->getTexture("textures/field-transparent3.png");
	// ResizeTexture will be called by Game::OnResize() during initialization,
	// it will initialize the other textures with the correct size.
	return true;
}
void ImageManager::SetDevice(irr::IrrlichtDevice* dev) {
    renderThread=std::this_thread::get_id();
	device = dev;
	driver = dev->getVideoDriver();
	irrFileSystem = dev->getFileSystem();
}
void ImageManager::ClearTexture() {
	loader.Reset();
	for(auto tit = tMap[0].begin(); tit != tMap[0].end(); ++tit) {
		if(tit->second)
			driver->removeTexture(tit->second);
	}
	for(auto tit = tMap[1].begin(); tit != tMap[1].end(); ++tit) {
		if(tit->second)
			driver->removeTexture(tit->second);
	}
	for(auto tit = tThumb.begin(); tit != tThumb.end(); ++tit) {
		if(tit->second && tit->second != tLoading)
			driver->removeTexture(tit->second);
	}
	for(auto tit = tFields.begin(); tit != tFields.end(); ++tit) {
		if(tit->second)
			driver->removeTexture(tit->second);
	}
	for(auto tit = tButton.begin(); tit != tButton.end(); ++tit) {
		if(tit->second)
			driver->removeTexture(tit->second);
	}
	for(auto tit = tButtonDefense.begin(); tit != tButtonDefense.end(); ++tit) {
		if(tit->second)
			driver->removeTexture(tit->second);
	}
	if(tBigPicture != nullptr) {
		driver->removeTexture(tBigPicture);
		tBigPicture = nullptr;
	}
	tMap[0].clear();
	tMap[1].clear();
	tThumb.clear();
	tFields.clear();
	tButton.clear();
	tButtonDefense.clear();
}
void ImageManager::ResizeTexture() {
	irr::s32 imgWidth = CARD_IMG_WIDTH * mainGame->xScale;
	irr::s32 imgHeight = CARD_IMG_HEIGHT * mainGame->yScale;
	irr::s32 imgWidthThumb = CARD_THUMB_WIDTH * mainGame->xScale;
	irr::s32 imgHeightThumb = CARD_THUMB_HEIGHT * mainGame->yScale;
	float mul = (mainGame->xScale > mainGame->yScale) ? mainGame->yScale : mainGame->xScale;
	irr::s32 imgWidthFit = CARD_IMG_WIDTH * mul;
	irr::s32 imgHeightFit = CARD_IMG_HEIGHT * mul;
	irr::s32 bgWidth = GAME_WINDOW_WIDTH * mainGame->xScale;
	irr::s32 bgHeight = GAME_WINDOW_HEIGHT * mainGame->yScale;
	float btnScale = 0.5f * (mainGame->gameConf.resize_select_window ? mainGame->yScale : 1.2f);
	irr::s32 btnImgWidth = CARD_IMG_WIDTH * btnScale;
	irr::s32 btnImgHeight = CARD_IMG_HEIGHT * btnScale;
	const char* coverFiles[2] = { "textures/cover.jpg", "textures/cover2.jpg" };
	driver->removeTexture(tCover[0]);
	if(tCover[1] != tCover[0])
		driver->removeTexture(tCover[1]);
	tCover[0] = GetTextureFromFile(coverFiles[0], imgWidth, imgHeight);
	tCover[1] = GetTextureFromFile(coverFiles[1], imgWidth, imgHeight);
	if(!tCover[1])
		tCover[1] = tCover[0];
	driver->removeTexture(tUnknown);
	driver->removeTexture(tUnknownFit);
	driver->removeTexture(tUnknownThumb);
	driver->removeTexture(tLoading);
	tLoading = GetTextureFromFile(coverFiles[0], imgWidthThumb, imgHeightThumb);
	if(!tLoading) {
		// If the cover image is missing, create a blank texture instead.
		// Keep a visible placeholder available while thumbnails are decoded.
		irr::video::IImage* blankImg = driver->createImage(irr::video::ECF_A8R8G8B8, irr::core::dimension2d<irr::u32>(imgWidthThumb, imgHeightThumb));
		blankImg->fill(0);
		tLoading = driver->addTexture("textures/loading", blankImg);
		blankImg->drop();
	}
	tUnknown = GetTextureFromFile("textures/unknown.jpg", CARD_IMG_WIDTH, CARD_IMG_HEIGHT);
	tUnknownFit = GetTextureFromFile("textures/unknown.jpg", imgWidthFit, imgHeightFit);
	tUnknownThumb = GetTextureFromFile("textures/unknown.jpg", imgWidthThumb, imgHeightThumb);
	driver->removeTexture(tBackGround);
	if(tBackGround_menu != tBackGround)
		driver->removeTexture(tBackGround_menu);
	if(tBackGround_deck != tBackGround)
		driver->removeTexture(tBackGround_deck);
	tBackGround = GetTextureFromFile("textures/bg.jpg", bgWidth, bgHeight);
	tBackGround_menu = GetTextureFromFile("textures/bg_menu.jpg", bgWidth, bgHeight);
	if(!tBackGround_menu)
		tBackGround_menu = tBackGround;
	tBackGround_deck = GetTextureFromFile("textures/bg_deck.jpg", bgWidth, bgHeight);
	if(!tBackGround_deck)
		tBackGround_deck = tBackGround;
	driver->removeTexture(tButtonFacedown[0]);
	if(tButtonFacedown[1] != tButtonFacedown[0])
		driver->removeTexture(tButtonFacedown[1]);
	driver->removeTexture(tButtonFacedownDefense[0]);
	if(tButtonFacedownDefense[1] != tButtonFacedownDefense[0])
		driver->removeTexture(tButtonFacedownDefense[1]);
	for(int i = 0; i < 2; ++i) {
		irr::video::IImage* coverImg = driver->createImageFromFile(coverFiles[i]);
		if(coverImg) {
			irr::video::IImage* coverResized = driver->createImage(coverImg->getColorFormat(), irr::core::dimension2d<irr::u32>(btnImgWidth, btnImgHeight));
			ImageUtility::Resize(coverImg, coverResized, mainGame->gameConf.use_image_scale_multi_thread);
			coverImg->drop();
			char name[256];
			mysnprintf(name, "btn_facedown/%d", i);
			tButtonFacedown[i] = driver->addTexture(name, coverResized);
			irr::video::IImage* coverRotated = ImageUtility::RotateImageCCW90(driver, coverResized);
			coverResized->drop();
			mysnprintf(name, "btn_facedown_defense/%d", i);
			tButtonFacedownDefense[i] = driver->addTexture(name, coverRotated);
			coverRotated->drop();
		} else if(i == 0) {
			tButtonFacedown[i] = nullptr;
			tButtonFacedownDefense[i] = nullptr;
		} else if(i == 1) {
			tButtonFacedown[i] = tButtonFacedown[0];
			tButtonFacedownDefense[i] = tButtonFacedownDefense[0];
		}
	}
}
/**
 * Convert image to texture, resizing if needed.
 * @param name Texture name (Irrlicht texture key).
 * @param srcimg Source image; will be dropped by this function.
 * @return Texture pointer. Remove via `driver->removeTexture` (do not `drop`).
 */
irr::video::ITexture* ImageManager::addTexture(const char* name, irr::video::IImage* srcimg, irr::s32 width, irr::s32 height) {
	if(srcimg == nullptr)
		return nullptr;
	irr::video::ITexture* texture;
	if(srcimg->getDimension() == irr::core::dimension2d<irr::u32>(width, height)) {
		texture = driver->addTexture(name, srcimg);
	} else {
		irr::video::IImage* destimg = driver->createImage(srcimg->getColorFormat(), irr::core::dimension2d<irr::u32>(width, height));
		ImageUtility::Resize(srcimg, destimg, mainGame->gameConf.use_image_scale_multi_thread);
		texture = driver->addTexture(name, destimg);
		destimg->drop();
	}
	srcimg->drop();
	return texture;
}
/**
 * Load image from file and convert to texture.
 * @return Texture pointer. Remove via `driver->removeTexture` (do not `drop`).
 */
irr::video::ITexture* ImageManager::GetTextureFromFile(const char* file, irr::s32 width, irr::s32 height) {
	irr::video::IImage* img = driver->createImageFromFile(file);
	if(img == nullptr) {
		return nullptr;
	}
	char name[256];
	mysnprintf(name, "%s/%d_%d", file, width, height);
	return addTexture(name, img, width, height);
}
/**
 * Load card picture from `expansions` or `pics` folder.
 * Files in the expansions directory have priority, allowing custom pictures to be loaded without modifying the original files.
 * If targetWidth / targetHeight are provided, libjpeg DCT-domain scaling is used for faster decoding.
 * Note that the actual dimensions of the returned image are near to but not same as the target dimensions.
 * @return Image pointer. Must be dropped after use.
 */
irr::video::IImage* ImageManager::GetImage(int code, irr::s32 targetWidth, irr::s32 targetHeight) {
	// Serialize archive reads with core script loading; decode only detached memory readers.
	auto reader = resources.OpenPicture(code,false,irrFileSystem);
	if(reader == nullptr)
		return nullptr;
	irr::video::IImage* img = ImageUtility::LoadJpegImage(driver, reader, targetWidth, targetHeight);
	if(img == nullptr) { reader->seek(0); img = driver->createImageFromFile(reader); }
	reader->drop();
	return img;
}
/**
 * Load card picture.
 * @return Texture pointer. Remove via `driver->removeTexture` (do not `drop`).
 */
irr::video::ITexture* ImageManager::GetTexture(int code, irr::s32 width, irr::s32 height) {
	irr::video::IImage* img = GetImage(code, width, height);
	if(img == nullptr) {
		return nullptr;
	}
	char name[256];
	mysnprintf(name, "pics/%d/%d_%d", code, width, height);
	return addTexture(name, img, width, height);
}
/**
 * Load managed card picture texture.
 * @param fit Resize to fit scale if true.
 * @return Texture pointer. Should NOT be removed nor dropped.
 */
irr::video::ITexture* ImageManager::GetTexture(int code, bool fit) {
	if(code == 0)
		return fit ? tUnknownFit : tUnknown;
	int width = CARD_IMG_WIDTH;
	int height = CARD_IMG_HEIGHT;
	if(fit) {
		float mul = mainGame->xScale;
		if(mainGame->xScale > mainGame->yScale)
			mul = mainGame->yScale;
		width = width * mul;
		height = height * mul;
	}
	auto tit = tMap[fit ? 1 : 0].find(code);
	if(tit == tMap[fit ? 1 : 0].end()) {
        if(mainGame->videoExporting) {
            // GPU uploads belong to the render thread, with no asynchronous replacement.
            if(std::this_thread::get_id()!=renderThread) return fit?tUnknownFit:tUnknown;
            auto texture=GetTexture(code,width,height);tMap[fit?1:0][code]=texture;return texture?texture:(fit?tUnknownFit:tUnknown);
        }
		loader.Enqueue({code,fit ? 1 : 0,width,height});
		return fit ? tUnknownFit : tUnknown;
	}
	if(tit->second)
		return tit->second;
	else
		return fit ? tUnknownFit : tUnknown;
}
/**
 * Load managed card picture texture with zoom.
 * @return Texture pointer. Should NOT be removed nor dropped.
 */
irr::video::ITexture* ImageManager::GetBigPicture(int code, float zoom) {
	if(code == 0)
		return tUnknownFit;
	if(tBigPicture != nullptr) {
		driver->removeTexture(tBigPicture);
		tBigPicture = nullptr;
	}
	irr::video::IImage* img = GetImage(code);
	if(img == nullptr) {
		return tUnknownFit;
	}
	char name[256];
	mysnprintf(name, "pics/%d/big", code);
	auto origsize = img->getDimension();
	tBigPicture = addTexture(name, img, origsize.Width * zoom, origsize.Height * zoom);
	return tBigPicture;
}
CardImageLoader::Image ImageManager::DecodeCardImage(const CardImageLoader::Request& request) {
    CardImageLoader::Image image(GetImage(request.code,request.width,request.height));
    if(image && image->getDimension()!=irr::core::dimension2du(request.width,request.height)) {
        CardImageLoader::Image resized(driver->createImage(image->getColorFormat(),irr::core::dimension2du(request.width,request.height)));
        if(!resized) return {};
        ImageUtility::Resize(image.get(),resized.get(),false);
        image=std::move(resized);
    }
    return image;
}
void ImageManager::UpdateTextures() {
    // Upload at most two images and stop after 2ms, keeping large decks out of one frame.
    const auto start=std::chrono::steady_clock::now();
    CardImageLoader::Result result;
    for(int count=0;count<2 && loader.Take(result);++count) {
        auto& r=result.request;
        irr::video::ITexture* texture=nullptr;
        if(result.image) {
            char name[128];mysnprintf(name,"pics/%d/async_%d_%d_%d",r.code,r.slot,r.width,r.height);
            texture=driver->addTexture(name,result.image.get());
        }
        (r.slot==2 ? tThumb : tMap[r.slot])[r.code]=texture;
        result.image.reset();
        if(std::chrono::steady_clock::now()-start>=std::chrono::milliseconds(2)) break;
    }
}
/** Load thumbnails without decoding on the render thread when background loading is enabled. */
irr::video::ITexture* ImageManager::GetTextureThumb(int code) {
    if(code==0) return tUnknownThumb;
    auto it=tThumb.find(code);
    if(it!=tThumb.end()) return it->second ? it->second : tUnknownThumb;
    const int width=std::max(1,int(CARD_THUMB_WIDTH*mainGame->xScale));
    const int height=std::max(1,int(CARD_THUMB_HEIGHT*mainGame->yScale));
    if(!mainGame->gameConf.use_image_load_background_thread) {
        auto texture=GetTexture(code,width,height);tThumb[code]=texture;
        return texture ? texture : tUnknownThumb;
    }
    loader.Enqueue({code,2,width,height});return tLoading;
}
/**
 * Load managed duel field texture.
 * @return Texture pointer. Should NOT be removed nor dropped.
 */
irr::video::ITexture* ImageManager::GetTextureField(int code) {
	if(code == 0)
		return nullptr;
	auto tit = tFields.find(code);
	if(tit == tFields.end()) {
		irr::s32 width = 512 * mainGame->xScale;
		irr::s32 height = 512 * mainGame->yScale;
        irr::video::ITexture* img = nullptr;
        if(auto reader = resources.OpenPicture(code,true,irrFileSystem)) {
            auto image = driver->createImageFromFile(reader);
            reader->drop();
            auto name = std::string("external/field/")+std::to_string(code);
            if(image) img = addTexture(name.c_str(),image,width,height);
        }
        tFields[code]=img;
        return img;
	}
	if(tit->second)
		return tit->second;
	else
		return nullptr;
}
/**
 * Load managed duel button (select card, atk/def position) texture.
 * @return Texture pointer. Should NOT be removed nor dropped.
 */
irr::video::ITexture* ImageManager::GetTextureButton(int code, bool defense) {
	if(code == 0)
		return nullptr;
	auto& cache = defense ? tButtonDefense : tButton;
	auto tit = cache.find(code);
	if(tit != cache.end())
		return tit->second;
	float btnScale = 0.5f * (mainGame->gameConf.resize_select_window ? mainGame->yScale : 1.2f);
	irr::s32 width = CARD_IMG_WIDTH * btnScale;
	irr::s32 height = CARD_IMG_HEIGHT * btnScale;
	irr::video::IImage* img = GetImage(code);
	if(!img) {
		cache[code] = nullptr;
		return nullptr;
	}
	irr::video::IImage* resized = driver->createImage(img->getColorFormat(), irr::core::dimension2d<irr::u32>(width, height));
	ImageUtility::Resize(img, resized, mainGame->gameConf.use_image_scale_multi_thread);
	img->drop();
	irr::video::ITexture* texture = nullptr;
	if(defense) {
		irr::video::IImage* rotated = ImageUtility::RotateImageCCW90(driver, resized);
		resized->drop();
		if(rotated) {
			char name[256];
			mysnprintf(name, "pics/%d/btn_defense", code);
			texture = driver->addTexture(name, rotated);
			rotated->drop();
		}
	} else {
		char name[256];
		mysnprintf(name, "pics/%d/btn", code);
		texture = driver->addTexture(name, resized);
		resized->drop();
	}
	cache[code] = texture;
	return texture;
}
}
