// Regression tests for UTF-8 field values, '%' in directory names, and
// malformed headers.

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <new>
#include <sstream>
#include <string>
#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#  define METAIO_TEST_ASAN
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define METAIO_TEST_ASAN
#  endif
#endif

#if defined(_WIN32)
#  include <direct.h>
#else
#  include <sys/stat.h>
#  include <unistd.h>
#endif

#include <metaArray.h>
#include <metaBlob.h>
#include <metaContour.h>
#include <metaDTITube.h>
#include <metaFEMObject.h>
#include <metaForm.h>
#include <metaImage.h>
#include <metaLandmark.h>
#include <metaLine.h>
#include <metaMesh.h>
#include <metaSurface.h>
#include <metaTransform.h>
#include <metaTube.h>
#include <metaTubeGraph.h>

namespace
{

int failures = 0;

void
Check(bool condition, const std::string & what)
{
  std::cout << what << ": " << (condition ? "PASSED" : "FAILED") << '\n';
  if (!condition)
  {
    ++failures;
  }
}

void
MakeDirectory(const char * name)
{
#if defined(_WIN32)
  _mkdir(name);
#else
  mkdir(name, 0777);
#endif
}

MetaImage *
NewRampImage()
{
  const int    dims[3] = { 4, 3, 2 };
  const double spacing[3] = { 1, 1, 1 };
  auto *       image = new MetaImage(3, dims, spacing, MET_UCHAR);
  for (int i = 0; i < 24; ++i)
  {
    image->ElementData(i, i);
  }
  return image;
}

bool
IsRamp(MetaImage & image)
{
  if (image.Quantity() != 24)
  {
    return false;
  }
  for (int i = 0; i < 24; ++i)
  {
    if (image.ElementData(i) != i)
    {
      return false;
    }
  }
  return true;
}

void
TestUtf8FieldValues()
{
  // Split literals keep hex escapes from absorbing the following letters.
  const char * const values[] = {
    "des caract\xC3\xA8" "res sp\xC3\xA9" "ciaux",
    "des caract\xC3\xA8" "res sp\xC3\xA9" "ci\xC3\xB6",
    "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E",
  };
  const char * const names[] = { "Utf8Middle", "Utf8End", "Utf8Only" };
  const char * const fileName = "testMeta16_utf8.mha";

  MetaImage * written = NewRampImage();
  for (int i = 0; i < 3; ++i)
  {
    written->AddUserField(names[i], MET_STRING, static_cast<int>(strlen(values[i])), values[i]);
  }
  const char * const padded = "trailing blanks  \t";
  written->AddUserField("Padded", MET_STRING, static_cast<int>(strlen(padded)), padded);
  Check(written->Write(fileName), "Write UTF-8 user fields");
  delete written;

  // Declared fields are read through the user field path, the rest through
  // the additional field path.
  MetaImage read;
  read.AddUserField(names[0], MET_STRING);
  read.AddUserField("Padded", MET_STRING);
  Check(read.Read(fileName), "Read UTF-8 user fields");

  auto * declared = static_cast<char *>(read.GetUserField(names[0]));
  Check(declared != nullptr && strcmp(declared, values[0]) == 0, "Declared UTF-8 field value");
  delete[] declared;

  auto * trimmed = static_cast<char *>(read.GetUserField("Padded"));
  Check(trimmed != nullptr && strcmp(trimmed, "trailing blanks") == 0, "Trailing ASCII blanks stripped");
  delete[] trimmed;

  for (int i = 1; i < 3; ++i)
  {
    bool found = false;
    for (int f = 0; f < read.GetNumberOfAdditionalReadFields(); ++f)
    {
      if (strcmp(read.GetAdditionalReadFieldName(f), names[i]) == 0)
      {
        found = strcmp(read.GetAdditionalReadFieldValue(f), values[i]) == 0;
      }
    }
    Check(found, std::string("Additional UTF-8 field value ") + names[i]);
  }
}

void
TestPercentInDirectory()
{
  const std::string directory = "testMeta16_2%concentration";
  MakeDirectory(directory.c_str());

  for (const bool compressed : { false, true })
  {
    const std::string suffix = compressed ? " compressed" : "";

    MetaImage * written = NewRampImage();
    written->CompressedData(compressed);
    const std::string single = directory + "/single.mhd";
    Check(written->Write(single.c_str()), "Write into '%' directory" + suffix);
    MetaImage singleRead;
    Check(singleRead.Read(single.c_str()) && IsRamp(singleRead), "Read from '%' directory" + suffix);

    const std::string sliced = directory + "/sliced.mhd";
    const char *      pattern = compressed ? "slice%03d.zraw" : "slice%03d.raw";
    Check(written->Write(sliced.c_str(), pattern), "Write slices into '%' directory" + suffix);
    MetaImage slicedRead;
    Check(slicedRead.Read(sliced.c_str()) && IsRamp(slicedRead), "Read slices from '%' directory" + suffix);
    delete written;
  }
}

void
TestMalformedHeaders()
{
  const std::string prefix = "ObjectType = Image\nNDims = 2\nDimSize = 4 4\nElementType = MET_UCHAR\n";
  // Enough data for a valid header, so that only the header can be rejected.
  const std::string pixels(64, 'p');
  const struct
  {
    const char * name;
    std::string  header;
  } cases[] = {
    { "Long word in slice pattern", prefix + "ElementDataFile = %03d" + std::string(200, 'A') + " 1 4 1\n" },
    { "Many words in slice pattern",
      prefix + "ElementDataFile = %03d seg00000000 seg11111111 seg22222222 seg33333333 seg44444444 "
               "seg55555555 seg66666666 seg77777777 seg88888888 1 4 1\n" },
    { "Oversized matrix",
      "ObjectType = Image\nNDims = 4096\nTransformMatrix = 1 0 0 1\nDimSize = 4 4\nElementType = MET_UCHAR\n"
      "ElementDataFile = LOCAL\n" },
    { "Empty LIST lines", prefix + "ElementDataFile = LIST\n\n\n\n" },
    { "Zero NDims", "ObjectType = Image\nNDims = 0\nDimSize = 4 4\nElementType = MET_UCHAR\nElementDataFile = %03d 1 4 1\n" },
    { "Negative NDims", "ObjectType = Image\nNDims = 2\nDimSize = 4 4\nNDims = -2\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n" + pixels },
    { "Negative DimSize",
      "ObjectType = Image\nNDims = 2\nDimSize = -4 -4\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n" + pixels },
    { "DimSize shorter than a redefined NDims",
      "ObjectType = Image\nNDims = 1\nDimSize = 4\nNDims = 3\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n" + pixels },
    { "Zero ElementNumberOfChannels", prefix + "ElementNumberOfChannels = 0\nElementDataFile = LOCAL\n" + pixels },
    { "Image size overflow",
      "ObjectType = Image\nNDims = 3\nDimSize = 2147483647 2147483647 2147483647\nElementType = MET_UCHAR\n"
      "ElementDataFile = LOCAL\n" },
    { "CompressedDataSize larger than the file",
      prefix + "CompressedData = True\nCompressedDataSize = 1000000000000000\nElementDataFile = LOCAL\n" },
    { "String conversion in slice pattern", prefix + "ElementDataFile = %s%s%s 1 4 1\n" },
    { "Two conversions in slice pattern", prefix + "ElementDataFile = %d%d 1 4 1\n" },
    { "Huge width in slice pattern", prefix + "ElementDataFile = %999999999d 1 4 1\n" },
    { "Zero slice step", prefix + "ElementDataFile = %03d 1 4 0\n" },
    { "Negative slice step", prefix + "ElementDataFile = %03d 1 4 -1\n" },
    { "Negative CompressedDataSize",
      prefix + "CompressedData = True\nCompressedDataSize = -425\nElementDataFile = LOCAL\n" },
  };

  for (const auto & testCase : cases)
  {
    const char * const fileName = "testMeta16_malformed.mha";
    {
      std::ofstream out(fileName, std::ios::binary);
      out << testCase.header;
    }
    MetaImage image;
    Check(!image.Read(fileName), std::string("Reject malformed header: ") + testCase.name);

    for (const unsigned int subSampling : { 1u, 2u })
    {
      MetaImage roi;
      int       indexMin[3] = { 0, 0, 0 };
      int       indexMax[3] = { 3, 3, 0 };
      Check(!roi.ReadROI(indexMin, indexMax, fileName, true, nullptr, subSampling),
            std::string("Reject malformed header in ROI: ") + testCase.name);
    }
  }

  // Two slices, written as slice001.raw and slice002.raw.
  MetaImage * written = NewRampImage();
  Check(written->Write("testMeta16_slices.mhd", "testMeta16_slice%03d.raw"), "Write slices");
  delete written;
  for (const char * const range : { "", " 1", " 1 2", " 1 2 1", " 1 9 1" })
  {
    for (const char * const conversion : { "%03d", "%.3d", "%03ld" })
    {
      const char * const fileName = "testMeta16_slicerange.mhd";
      {
        std::ofstream out(fileName, std::ios::binary);
        out << "ObjectType = Image\nNDims = 3\nDimSize = 4 3 2\nElementType = MET_UCHAR\n"
            << "ElementDataFile = testMeta16_slice" << conversion << ".raw" << range << '\n';
      }
      MetaImage image;
      Check(image.Read(fileName) && IsRamp(image), std::string("Read slice pattern ") + conversion + range);

      MetaImage roi;
      int       indexMin[3] = { 0, 0, 0 };
      int       indexMax[3] = { 3, 2, 1 };
      Check(roi.ReadROI(indexMin, indexMax, fileName) && IsRamp(roi),
            std::string("Read ROI with slice pattern ") + conversion + range);
    }
  }

  int     nWords = 0;
  char ** words = nullptr;
  const std::string longWord(200, 'B');
  MET_StringToWordArray(("short " + longWord).c_str(), &nWords, &words);
  Check(nWords == 2 && strcmp(words[0], "short") == 0 && strlen(words[1]) == METAIO_MAX_WORD_SIZE - 1,
        "MET_StringToWordArray truncates long words");
  for (int i = 0; i < nWords; ++i)
  {
    delete[] words[i];
  }
  delete[] words;

  const struct
  {
    const char * text;
    int          count;
  } spacings[] = { { "", 0 }, { "   ", 0 }, { "a", 1 }, { " a b", 2 }, { "a b  ", 2 }, { "a   b", 2 }, { "  a  b    c ", 3 } };
  for (const auto & spacing : spacings)
  {
    const bool ok = MET_StringToWordArray(spacing.text, &nWords, &words);
    Check(ok && nWords == spacing.count && (nWords == 0 || words[nWords - 1][0] == 'a' + nWords - 1),
          std::string("MET_StringToWordArray splits '") + spacing.text + "'");
    for (int i = 0; i < nWords; ++i)
    {
      delete[] words[i];
    }
    delete[] words;
  }
}

void
TestLongStringFields()
{
  // String header values longer than the char[255] members must be truncated,
  // not copied past them into the following members.
  const std::string longValue(450, 'N');
  {
    std::ofstream out("testMeta16_longstrings.mha", std::ios::binary);
    out << "ObjectType = Image\nNDims = 2\nComment = " << longValue << "\nObjectSubType = " << longValue
        << "\nName = " << longValue << "\nAcquisitionDate = " << longValue
        << "\nDimSize = 2 2\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n";
    out.write("\x01\x02\x03\x04", 4);
  }
  MetaImage    reference;
  MetaImage    image;
  const bool   ok = image.Read("testMeta16_longstrings.mha");
  Check(ok && strlen(image.Name()) == 254 && strlen(image.Comment()) == 254 &&
          strlen(image.ObjectSubTypeName()) == 254 && strlen(image.AcquisitionDate()) == 254,
        "Truncate long string fields");

  {
    std::ofstream out("testMeta16_longform.meta", std::ios::binary);
    out << "ObjectType = Form\nFormTypeName = " << longValue << "\nName = " << longValue << "\nComment = " << longValue
        << '\n';
  }
  MetaForm form;
  form.Read("testMeta16_longform.meta");
  Check(strlen(form.FormTypeName()) == 254 && strlen(form.Name()) == 254 && strlen(form.Comment()) == 254,
        "Truncate long form fields");
  Check(image.GetDoublePrecision() == reference.GetDoublePrecision(), "Long Name leaves following members intact");
}

void
TestLongDTIPointDim()
{
  // A PointDim header value longer than 255 bytes must not overflow a stack buffer.
  std::string pointDim("x y z");
  for (int i = 0; pointDim.size() < 400; ++i)
  {
    pointDim += " t" + std::to_string(i);
  }
  {
    std::ofstream out("testMeta16_longpointdim.tre", std::ios::binary);
    out << "ObjectType = Tube\nObjectSubType = DTI\nNDims = 3\nPointDim = " << pointDim
        << "\nNPoints = 0\nPoints = \n";
  }
  MetaDTITube tube;
  Check(tube.Read("testMeta16_longpointdim.tre") && strlen(tube.PointDim()) == pointDim.size(),
        "Read long DTI PointDim");
}

void
TestLongUnknownKey()
{
  // An unknown header key longer than the 255-byte field name must be truncated.
  const std::string longKey(400, 'K');
  {
    std::ofstream out("testMeta16_longkey.mha", std::ios::binary);
    out << "ObjectType = Image\nNDims = 2\n" << longKey
        << " = v\nDimSize = 2 2\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n";
    out.write("\x01\x02\x03\x04", 4);
  }
  MetaImage  image;
  const bool ok = image.Read("testMeta16_longkey.mha");
  Check(ok && image.GetNumberOfAdditionalReadFields() == 1 && strlen(image.GetAdditionalReadFieldName(0)) == 254 &&
          strcmp(image.GetAdditionalReadFieldValue(0), "v") == 0,
        "Truncate long unknown header key");
}

// Write a header and read it back with the given object type.
template <typename TObject>
bool
ReadText(TObject & object, const std::string & text)
{
  const char * const fileName = "testMeta16_text.meta";
  {
    std::ofstream out(fileName, std::ios::binary);
    out << text;
  }
  return object.Read(fileName);
}

std::string
Repeat(const std::string & word, int count)
{
  std::string result;
  for (int i = 0; i < count; ++i)
  {
    result += word;
  }
  return result;
}

void
TestPointDimColumns()
{
  // One ASCII point with far more columns than the object has members.
  // PointDim is longer than the 255-byte buffers that most objects keep it in.
  const std::string columns = "\nNPoints = 1\nPoints = \n" + Repeat("2 ", 160) + "\n";
  const std::string pointDim = "NDims = 3\nElementType = MET_FLOAT\nPointDim = x y z" + Repeat(" t", 150) + columns;

  MetaTube tube;
  Check(ReadText(tube, "ObjectType = Tube\n" + pointDim) && tube.GetPoints().front()->m_X[2] == 2,
        "Tube with many point columns");
  MetaDTITube dtiTube;
  Check(ReadText(dtiTube, "ObjectType = Tube\nObjectSubType = DTI\nNDims = 3\nPointDim = x y z" + Repeat(" t", 150) + columns) &&
          dtiTube.GetPoints().front()->m_X[2] == 2,
        "DTI tube with many point columns");
  MetaBlob blob;
  Check(ReadText(blob, "ObjectType = Blob\n" + pointDim) && blob.GetPoints().front()->m_X[2] == 2,
        "Blob with many point columns");
  MetaLandmark landmark;
  Check(ReadText(landmark, "ObjectType = Landmark\n" + pointDim) && landmark.GetPoints().front()->m_X[2] == 2,
        "Landmark with many point columns");
  MetaSurface surface;
  Check(ReadText(surface, "ObjectType = Surface\n" + pointDim) && surface.GetPoints().front()->m_X[2] == 2,
        "Surface with many point columns");
  MetaTubeGraph graph;
  Check(ReadText(graph, "ObjectType = TubeGraph\nNDims = 3\nPointDim = r p" + Repeat(" t", 117) + " txx" + columns) &&
          graph.GetPoints().front()->m_R == 2,
        "Tube graph without node column and with truncated tensor");

  MetaTubeGraph longGraph;
  Check(ReadText(longGraph, "ObjectType = TubeGraph\nNDims = 3\nPointDim = r p" + Repeat(" t", 150) + columns) &&
          strlen(longGraph.PointDim()) == 254,
        "Truncate tube graph PointDim");
  MetaLine line;
  Check(ReadText(line, "ObjectType = Line\n" + pointDim) && strlen(line.PointDim()) == 254, "Truncate line PointDim");
  MetaMesh mesh;
  ReadText(mesh,
           "ObjectType = Mesh\nNDims = 3\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\nCellDataType = MET_FLOAT\n"
           "NCellTypes = 0\nPointDim = ID x y" + Repeat(" t", 150) + "\nNPoints = 1\nPoints = \n1 2 3 4\n");
  Check(mesh.GetPoints().size() == 1 && mesh.GetPoints().front()->m_X[2] == 4, "Mesh with long PointDim");
  MetaContour longContour;
  Check(ReadText(longContour,
                 "ObjectType = Contour\nNDims = 3\nClosed = 0\nControlPointDim = id" + Repeat(" t", 150) +
                   "\nNControlPoints = 1\nControlPoints = \n" + Repeat("2 ", 160) +
                   "\nInterpolation = MET_EXPLICIT\nInterpolatedPointDim = id" + Repeat(" t", 150) +
                   "\nNInterpolatedPoints = 1\nInterpolatedPoints = \n" + Repeat("2 ", 160) + "\n") &&
          strlen(longContour.ControlPointDim()) == 254 && strlen(longContour.InterpolatedPointDim()) == 254,
        "Truncate contour point dimensions");

  MetaTube tube1D;
  Check(ReadText(tube1D, "ObjectType = Tube\nNDims = 1\nPointDim = id x r\nNPoints = 1\nPoints = \n1 2 3\n") &&
          tube1D.GetPoints().front()->m_X[0] == 2,
        "Read 1D tube");
  for (const char * const column : { "y", "ty", "v1y", "v2y" })
  {
    MetaTube tubeY;
    Check(!ReadText(tubeY,
                    std::string("ObjectType = Tube\nNDims = 1\nPointDim = id x ") + column +
                      "\nNPoints = 1\nPoints = \n1 2 3\n"),
          std::string("Reject 1D tube with column ") + column);
  }
  MetaLine line0D;
  Check(!ReadText(line0D,
                  "ObjectType = Line\nNDims = 0\nElementType = MET_FLOAT\nPointDim = x\nNPoints = 1\nPoints = \n1 2 3 4\n"),
        "Reject 0D line point");

  // The default PointDim names z, which a 2D point does not have.
  MetaBlob blob2D;
  Check(ReadText(blob2D,
                 "ObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y z red green blue alpha\n"
                 "NPoints = 1\nPoints = \n1 2 3 4 5 6 7\n") &&
          blob2D.GetPoints().front()->m_X[1] == 2,
        "2D blob with a z column");

  MetaContour contour;
  Check(!ReadText(contour,
                  "ObjectType = Contour\nNDims = 3\nClosed = 0\nControlPointDim = id x\nNControlPoints = 1\nControlPoints = \n1 2\n"
                  "Interpolation = MET_NO_INTERPOLATION\n"),
        "Reject contour with too few point columns");

  // Text that is not a number sets failbit but not eofbit; this must not hang.
  MetaBlob garbage;
  Check(!ReadText(garbage, "ObjectType = Blob\nNDims = 3\nElementType = MET_FLOAT\nPointDim = x y z\nNPoints = 1\nPoints = \n?? ?? ??\n"),
        "Reject unparsable point text");
}

void
TestFixedSizeMembers()
{
  // Array lengths follow the NDims value in effect when the array is read, so
  // a later, smaller NDims must not leave the longer length unchecked.
  const std::string redefined = "NDims = 4000\nCenterOfRotation = " + Repeat("3 ", 4000) +
                                "\nGridSpacing = " + Repeat("3 ", 4000) + "\nNDims = 3\n";
  MetaTransform transform;
  Check(ReadText(transform, "ObjectType = Transform\n" + redefined + "Order = 1\nNParameters = 1\nParameters = \n1\n") &&
          transform.CenterOfRotation()[2] == 3 && transform.GridSpacing()[2] == 3 && transform.GridSpacing()[3] == 1,
        "Bound arrays when NDims is redefined");

  MetaImage image;
  Check(ReadText(image,
                 "ObjectType = Image\nNDims = 1\nElementSize = 5\nSequenceID = 5\nNDims = 2\nDimSize = 2 2\n"
                 "ElementType = MET_UCHAR\nElementDataFile = LOCAL\n0123") &&
          image.ElementSize()[0] == 5 && image.ElementSize()[1] == 1 && image.SequenceID(1) == 0,
        "Ignore image array values that the header does not have");

  MetaMesh mesh;
  ReadText(mesh,
           "ObjectType = Mesh\nNDims = 10\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\nCellDataType = MET_FLOAT\n"
           "NCellTypes = 0\nPointDim = ID x y ...\nNPoints = 1\nPoints = \n1 2 3 4 5 6 7 8 9 10 11\n");
  Check(mesh.GetPoints().size() == 1 && mesh.GetPoints().front()->m_X[9] == 11, "Read 10D mesh point");

  MetaFEMObject fem;
  Check(!ReadText(fem, "ObjectType = FEMObject\nNDims = 3\nElementDataFile = LOCAL\n<Node>\n0\n40 " + Repeat("1 ", 40) + "\n"),
        "Reject FEM node with too many coordinates");
}

// Write two binary points as the given element type and read them back.
template <typename TObject, typename TPoint>
bool
RoundTripPoints(MET_ValueEnumType elementType)
{
  const char * const fileName = "testMeta16_points.meta";
  TObject            written(3);
  written.BinaryData(true);
  written.ElementType(elementType);
  for (int p = 0; p < 2; ++p)
  {
    auto * point = new TPoint(3);
    for (int d = 0; d < 3; ++d)
    {
      point->m_X[d] = static_cast<float>(10 * p + d + 1);
    }
    written.GetPoints().push_back(point);
  }
  if (!written.Write(fileName))
  {
    return false;
  }

  TObject read;
  if (!read.Read(fileName) || read.GetPoints().size() != 2)
  {
    return false;
  }
  return read.GetPoints().front()->m_X[2] == 3 && read.GetPoints().back()->m_X[0] == 11 &&
         read.GetPoints().back()->m_X[2] == 13;
}

void
TestPointElementTypes()
{
  for (const auto elementType : { MET_FLOAT, MET_DOUBLE, MET_SHORT, MET_UCHAR })
  {
    const std::string suffix = std::string(" points stored as ") + MET_ValueTypeName[elementType];
    Check(RoundTripPoints<MetaLine, LinePnt>(elementType), "Line" + suffix);
    Check(RoundTripPoints<MetaSurface, SurfacePnt>(elementType), "Surface" + suffix);
    Check(RoundTripPoints<MetaBlob, BlobPnt>(elementType), "Blob" + suffix);
    Check(RoundTripPoints<MetaLandmark, LandmarkPnt>(elementType), "Landmark" + suffix);
    Check(RoundTripPoints<MetaDTITube, DTITubePnt>(elementType), "DTI tube" + suffix);

    MetaTubeGraph graph(3);
    graph.BinaryData(true);
    graph.ElementType(elementType);
    for (int p = 0; p < 2; ++p)
    {
      auto * point = new TubeGraphPnt(3);
      point->m_GraphNode = p + 5;
      point->m_T[8] = static_cast<float>(p + 7);
      graph.GetPoints().push_back(point);
    }
    MetaTubeGraph graphRead;
    Check(graph.Write("testMeta16_graph.meta") && graphRead.Read("testMeta16_graph.meta") &&
            graphRead.GetPoints().size() == 2 && graphRead.GetPoints().front()->m_GraphNode == 5 &&
            graphRead.GetPoints().back()->m_GraphNode == 6 && graphRead.GetPoints().back()->m_T[8] == 8,
          "Tube graph" + suffix);
  }

  // MetaTube has no ElementType setter, so build the file by hand.
  const double doubles[6] = { 1, 2, 3, 11, 12, 13 };
  MetaTube     doubleTube;
  Check(ReadText(doubleTube,
                 "ObjectType = Tube\nNDims = 3\nBinaryData = True\nPointDim = x y z\nElementType = MET_DOUBLE\n"
                 "NPoints = 2\nPoints = \n" +
                   std::string(reinterpret_cast<const char *>(doubles), sizeof(doubles)) + "\n") &&
          doubleTube.GetPoints().size() == 2 && doubleTube.GetPoints().back()->m_X[2] == 13,
        "Tube points stored as MET_DOUBLE");
  doubleTube.BinaryData(true);
  MetaTube doubleTubeRead;
  Check(doubleTube.Write("testMeta16_tube.meta") && doubleTubeRead.Read("testMeta16_tube.meta") &&
          doubleTubeRead.GetPoints().size() == 2 && doubleTubeRead.GetPoints().front()->m_X[0] == 1 &&
          doubleTubeRead.GetPoints().back()->m_X[2] == 13,
        "Rewrite tube points stored as MET_DOUBLE");

  const std::string header = "ObjectType = Line\nNDims = 3\nBinaryData = True\nPointDim = x y z v1x v1y v1z\n";
  MetaLine          unknownType;
  Check(!ReadText(unknownType, header + "ElementType = MET_STRING\nNPoints = 1\nPoints = \n" + Repeat("0", 100)),
        "Reject non-numeric point type");
  MetaLine tooManyPoints;
  Check(!ReadText(tooManyPoints, header + "ElementType = MET_FLOAT\nNPoints = 2000000000\nPoints = \n" + Repeat("0", 100)),
        "Reject point count larger than the file");
  MetaDTITube tooFewColumns;
  Check(!ReadText(tooFewColumns,
                  "ObjectType = Tube\nObjectSubType = DTI\nNDims = 3\nBinaryData = True\nPointDim = x y z tensor7\n"
                  "NPoints = 1\nPoints = \n" +
                    Repeat("0", 16)),
        "Reject DTI tube without tensor columns");
}

void
TestMeshAndContourCounts()
{
  const std::string header = "ObjectType = Mesh\nNDims = 3\nBinaryData = True\nPointType = MET_FLOAT\n"
                             "PointDataType = MET_FLOAT\nCellDataType = MET_FLOAT\nNCellTypes = 0\nPointDim = ID x y ...\n";
  const std::string noPoints = header + "NPoints = 0\nPoints = \n";
  const std::string zeros(16, '\0');

  MetaMesh points;
  Check(!ReadText(points, header + "NPoints = 268435457\nPoints = \n" + zeros), "Reject overflowing mesh NPoints");
  MetaMesh links;
  Check(!ReadText(links, noPoints + "NCellLinks = 50\nCellLinksSize = 4\nCellLinks = \n" + zeros + "\n"),
        "Reject mesh NCellLinks larger than its data");
  MetaMesh pointData;
  Check(!ReadText(pointData, noPoints + "NPointData = 50\nPointDataSize = 16\nPointData = \n" + zeros + "\n"),
        "Reject mesh NPointData larger than its data");
  MetaMesh cellData;
  Check(!ReadText(cellData, noPoints + "NCellData = 50\nCellDataSize = 16\nCellData = \n" + zeros + "\n"),
        "Reject mesh NCellData larger than its data");

  // The remaining counts wrap around to the size of the data in 32-bit arithmetic.
  MetaMesh cells;
  Check(!ReadText(cells,
                  "ObjectType = Mesh\nNDims = 3\nBinaryData = True\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\n"
                  "CellDataType = MET_FLOAT\nNCellTypes = 1\nPointDim = ID x y ...\nNPoints = 0\nPoints = \n"
                  "CellType = VRTX\nNCells = 536870913\nCells = \n" +
                    std::string(8, '\0')),
        "Reject overflowing mesh NCells");

  const std::string contour = "ObjectType = Contour\nNDims = 3\nBinaryData = True\nClosed = 0\n"
                              "ControlPointDim = id x y z xp yp zp v1 v2 v3 r g b a\nNControlPoints = ";
  MetaContour controlPoints;
  Check(!ReadText(controlPoints, contour + "76695845\nControlPoints = \n" + std::string(24, '\0')),
        "Reject overflowing contour NControlPoints");
  MetaContour interpolatedPoints;
  Check(!ReadText(interpolatedPoints,
                  contour + "0\nControlPoints = \nInterpolation = MET_EXPLICIT\nInterpolatedPointDim = id x y z r g b a\n"
                            "NInterpolatedPoints = 134217729\nInterpolatedPoints = \n" +
                    std::string(32, '\0')),
        "Reject overflowing contour NInterpolatedPoints");
}

bool
ConstructorThrows(const int * dimSize, const double * spacing)
{
  try
  {
    MetaImage image(3, dimSize, spacing, MET_UCHAR);
  }
  catch (const std::bad_alloc &)
  {
    return true;
  }
  return false;
}

void
TestImpossibleImageSizes()
{
  // The constructors report an impossible size by throwing.
  const double spacing[3] = { 1, 1, 1 };
  const int    negative[3] = { 4, -3, 2 };
  Check(ConstructorThrows(negative, spacing), "Constructor rejects negative size");
#if !defined(METAIO_TEST_ASAN) // which aborts on such a large allocation
  const int huge[3] = { 100000, 100000, 100000 };
  Check(ConstructorThrows(huge, spacing), "Constructor reports failed allocation");
  MetaImage hugeImage;
  Check(!ReadText(hugeImage,
                  "ObjectType = Image\nNDims = 3\nDimSize = 99999 99999 99999\nElementType = MET_UCHAR\n"
                  "ElementDataFile = LOCAL\n") &&
          hugeImage.Quantity() == 0,
        "Reject image that does not fit in memory");
#endif
}

void
TestSliceRanges()
{
  // TestMalformedHeaders wrote these slice files, so only the range can be rejected.
  const std::string slices = "ObjectType = Image\nNDims = 3\nDimSize = 4 3 2\nElementType = MET_UCHAR\n"
                             "ElementDataFile = testMeta16_slice%03d.raw ";
  for (const char * const range : { "1 1 1", "2 1 1", "2 1", "1 2 2", "1 2 0", "2 2 -1", "1e300", "2147483647", "1 1e300 1" })
  {
    MetaImage image;
    Check(!ReadText(image, slices + range + '\n'), std::string("Reject slice range ") + range);
  }

  // Slice numbers near the limits of int must not wrap around.
  const char * const farSlices[] = { "testMeta16_far0.raw", "testMeta16_far2000000000.raw", "testMeta16_far-294967296.raw" };
  for (const char * const farSlice : farSlices)
  {
    std::ofstream(farSlice, std::ios::binary) << std::string(12, 'f');
  }
  for (const char * const range : { "0 0 2000000000", "2000000000 0 2000000000" })
  {
    const char * const fileName = "testMeta16_far.mhd";
    std::ofstream(fileName, std::ios::binary)
      << "ObjectType = Image\nNDims = 3\nDimSize = 4 3 2\nElementType = MET_UCHAR\n"
      << "ElementDataFile = testMeta16_far%d.raw " << range << '\n';
    MetaImage roi;
    int       indexMin[3] = { 0, 0, 0 };
    int       indexMax[3] = { 3, 2, 1 };
    const bool ok = roi.ReadROI(indexMin, indexMax, fileName);
    Check(ok == (range[0] == '0') && (!ok || roi.ElementData(23) == 'f'), std::string("Read ROI with slice range ") + range);
  }
}

void
TestSlicesInROI()
{
  // A 2x2x4 image with one file per slice; each slice holds its own number.
  std::string list;
  for (int slice = 0; slice < 4; ++slice)
  {
    const std::string name = "testMeta16_roi" + std::to_string(2 * slice + 1) + ".raw";
    std::ofstream(name, std::ios::binary) << std::string(4, static_cast<char>(slice));
    list += name + '\n';
  }
  const std::string shortList = list.substr(0, list.size() / 4 * 3);
  const std::string header = "ObjectType = Image\nNDims = 3\nDimSize = 2 2 4\nElementType = MET_UCHAR\nElementDataFile = ";
  const struct
  {
    const char * name;
    std::string  dataFile;
    int          files;
  } cases[] = { { "stepped pattern", "testMeta16_roi%d.raw 1 7 2\n", 4 },
                { "list", "LIST\n" + list, 4 },
                { "short list", "LIST\n" + shortList, 3 } };

  for (const auto & testCase : cases)
  {
    const char * const fileName = "testMeta16_roi.mhd";
    std::ofstream(fileName, std::ios::binary) << header << testCase.dataFile;
    for (int first = 0; first < 4; ++first)
    {
      for (int last = first; last < 4; ++last)
      {
        MetaImage roi;
        int       indexMin[3] = { 0, 0, first };
        int       indexMax[3] = { 1, 1, last };
        bool      ok = roi.ReadROI(indexMin, indexMax, fileName) == (last < testCase.files);
        for (int i = 0; ok && last < testCase.files && i < 4 * (last - first + 1); ++i)
        {
          ok = roi.ElementData(i) == first + i / 4;
        }
        Check(ok, std::string("Read ROI of ") + testCase.name + ", slices " + std::to_string(first) + " to " + std::to_string(last));
      }
    }
  }
}

void
TestShortCompressedData()
{
  // The compressed data is complete, but holds fewer pixels than DimSize asks for.
  std::streamoff        compressedSize = 0;
  const unsigned char   pixels[100] = {};
  const unsigned char * compressed = MET_PerformCompression(pixels, sizeof(pixels), &compressedSize, 2);
  const char * const    fileName = "testMeta16_shortcompressed.mha";
  {
    std::ofstream out(fileName, std::ios::binary);
    out << "ObjectType = Image\nNDims = 2\nBinaryData = True\nCompressedData = True\nCompressedDataSize = " << compressedSize
        << "\nDimSize = 64 64\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n";
    out.write(reinterpret_cast<const char *>(compressed), compressedSize);
  }
  delete[] compressed;

  MetaImage image;
  Check(!image.Read(fileName), "Reject short compressed data");
  MetaImage roi;
  int       indexMin[2] = { 0, 0 };
  int       indexMax[2] = { 63, 63 };
  Check(!roi.ReadROI(indexMin, indexMax, fileName), "Reject short compressed data in ROI");
}

void
TestTransformParameters()
{
  const double  first[3] = { 1, 2, 3 };
  const double  second[2] = { 4, 5 };
  MetaTransform transform(3);
  transform.Parameters(3, first);
  transform.Parameters(2, second);
  Check(transform.NParameters() == 2 && transform.Parameters()[1] == 5, "Replace transform parameters");

  MetaTransform transformRead;
  Check(transform.Write("testMeta16_transform.tfm") && transformRead.Read("testMeta16_transform.tfm") &&
          transformRead.NParameters() == 2 && transformRead.Parameters()[1] == 5,
        "Write and read transform parameters");

  const double  values[4] = { 0.5, -1234.25, 1e-30, 1e300 };
  MetaTransform binary(3);
  binary.BinaryData(true);
  binary.Parameters(4, values);
  MetaTransform binaryRead;
  Check(binary.Write("testMeta16_transform.tfm") && binaryRead.Read("testMeta16_transform.tfm") &&
          binaryRead.NParameters() == 4 && std::equal(values, values + 4, binaryRead.Parameters()),
        "Write and read binary transform parameters");
}

// Write an object with ASCII points and read it back. Then remove the points'
// values from the end of the file, one at a time; none of the results is valid.
template <typename TObject, typename TPoint>
void
TestASCIIPoints(const std::string & name, int nDims)
{
  const char * const fileName = "testMeta16_ascii.meta";
  const std::string  what = name + ' ' + std::to_string(nDims) + "D";
  TObject            written(nDims);
  for (int p = 0; p < 2; ++p)
  {
    auto * point = new TPoint(nDims);
    for (int d = 0; d < nDims; ++d)
    {
      point->m_X[d] = static_cast<float>(10 * p + d + 1);
    }
    written.GetPoints().push_back(point);
  }
  TObject read;
  bool    ok = written.Write(fileName) && read.Read(fileName) && read.GetPoints().size() == 2;
  for (int d = 0; ok && d < nDims; ++d)
  {
    ok = read.GetPoints().front()->m_X[d] == static_cast<float>(d + 1) &&
         read.GetPoints().back()->m_X[d] == static_cast<float>(d + 11);
  }
  Check(ok, "Write and read ASCII " + what);

  std::ostringstream text;
  text << std::ifstream(fileName, std::ios::binary).rdbuf();
  std::string  contents = text.str();
  const size_t header = contents.find("Points = ", contents.find("NPoints = ") + 10) + 9;
  int          removed = 0;
  int          accepted = 0;
  for (;;)
  {
    contents.erase(contents.find_last_not_of(" \n") + 1);
    contents.erase(contents.find_last_of(" \n") + 1);
    if (contents.size() <= header)
    {
      break;
    }
    TObject truncated;
    ++removed;
    accepted += ReadText(truncated, contents) ? 1 : 0;
  }
  Check(removed > 2 * nDims && accepted == 0, "Reject truncated ASCII " + what);
}

template <typename TObject>
void
TestCounts(const std::string & name, const std::string & before, const std::string & after)
{
  for (const char * const count : { "-1", "3000000000", "2000000000", "1e300" })
  {
    TObject object;
    Check(!ReadText(object, before + count + after), "Reject " + name + " = " + count);
  }
}

void
TestTruncatedASCII()
{
  for (const int nDims : { 2, 3 })
  {
    TestASCIIPoints<MetaBlob, BlobPnt>("blob", nDims);
    TestASCIIPoints<MetaDTITube, DTITubePnt>("DTI tube", nDims);
    TestASCIIPoints<MetaLandmark, LandmarkPnt>("landmark", nDims);
    TestASCIIPoints<MetaLine, LinePnt>("line", nDims);
    TestASCIIPoints<MetaSurface, SurfacePnt>("surface", nDims);
    TestASCIIPoints<MetaTube, TubePnt>("tube", nDims);
  }

  const std::string arrayHeader = "ObjectType = Array\nLength = 3\nElementType = MET_FLOAT\nBinaryData = ";
  MetaArray         array;
  Check(ReadText(array, arrayHeader + "False\nElementDataFile = LOCAL\n1 2 3\n") && array.ElementData(2) == 3, "Read ASCII array");
  MetaArray truncatedArray;
  Check(!ReadText(truncatedArray, arrayHeader + "False\nElementDataFile = LOCAL\n1 2"), "Reject truncated ASCII array");
  MetaArray truncatedBinaryArray;
  Check(!ReadText(truncatedBinaryArray, arrayHeader + "True\nElementDataFile = LOCAL\n12345678"),
        "Reject truncated binary array");

  for (const char * const size : { "Length = -1", "Length = 1073741825", "Length = 1e300", "Length = 65536\nElementNumberOfChannels = 65537",
                                   "Length = 3\nElementNumberOfChannels = 0" })
  {
    MetaArray badSize;
    Check(!ReadText(badSize, std::string("ObjectType = Array\n") + size +
                               "\nElementType = MET_FLOAT\nBinaryData = False\nElementDataFile = LOCAL\n1 2 3 4 5 6 7 8 \n"),
          std::string("Reject array with ") + size);
  }
  MetaArray stringArray;
  Check(!ReadText(stringArray, "ObjectType = Array\nLength = 2\nElementType = MET_STRING\nBinaryData = False\n"
                               "ElementDataFile = LOCAL\n123456789 123456789 \n"),
        "Reject array of strings");
  MetaImage stringImage;
  Check(!ReadText(stringImage, "ObjectType = Image\nNDims = 1\nDimSize = 2\nElementType = MET_STRING\nBinaryData = False\n"
                               "ElementDataFile = LOCAL\n123456789 123456789 \n"),
        "Reject image of strings");

  const std::string points = "\nPoints = \n1 2 3 4 5 6 7\n";
  const std::string rgba = "NDims = 3\nPointDim = x y z red green blue alpha\nNPoints = ";
  TestCounts<MetaBlob>("blob NPoints", "ObjectType = Blob\n" + rgba, points);
  TestCounts<MetaLandmark>("landmark NPoints", "ObjectType = Landmark\n" + rgba, points);
  TestCounts<MetaLine>("line NPoints", "ObjectType = Line\n" + rgba, points);
  TestCounts<MetaSurface>("surface NPoints", "ObjectType = Surface\n" + rgba, points);
  TestCounts<MetaTube>("tube NPoints", "ObjectType = Tube\n" + rgba, points);
  TestCounts<MetaDTITube>("DTI tube NPoints", "ObjectType = Tube\nObjectSubType = DTI\n" + rgba, points);
  TestCounts<MetaTubeGraph>("tube graph NPoints", "ObjectType = TubeGraph\nNDims = 3\nPointDim = Node r p\nNPoints = ", points);
  TestCounts<MetaTransform>(
    "transform NParameters", "ObjectType = Transform\nNDims = 3\nNParameters = ", "\nParameters = \n1 2 3\n");
  TestCounts<MetaTransform>("binary transform NParameters",
                            "ObjectType = Transform\nNDims = 3\nBinaryData = True\nNParameters = ",
                            "\nParameters = \n" + std::string(24, '\0'));

  // After the last value of a block, the readers skip to the end of the line, so
  // that value is followed by a space, as the writers do.
  const std::string mesh = "ObjectType = Mesh\nNDims = 3\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\n"
                           "CellDataType = MET_FLOAT\nNCellTypes = 1\nPointDim = ID x y ...\nNPoints = ";
  const std::string meshCells = "1\nPoints = \n0 1 2 3 \nCellType = LNE\nNCells = ";
  const std::string meshLinks = meshCells + "1\nCells = \n0 5 6 \nNCellLinks = ";
  TestCounts<MetaMesh>("mesh NPoints", mesh, "\nPoints = \n0 1 2 3\n");
  TestCounts<MetaMesh>("mesh NCells", mesh + meshCells, "\nCells = \n0 5 6\n");
  TestCounts<MetaMesh>("mesh NCellLinks", mesh + meshLinks, "\nCellLinks = \n0 2 8 9\n");
  for (const char * const count : { "-1", "3", "2000000000" })
  {
    MetaMesh badLink;
    Check(!ReadText(badLink, mesh + meshLinks + "1\nCellLinks = \n0 " + count + " 8 9\n"),
          std::string("Reject mesh cell link count ") + count);
  }
  MetaMesh   completeMesh;
  const bool meshRead = ReadText(completeMesh, mesh + meshLinks + "1\nCellLinks = \n0 2 8 9\n");
  Check(meshRead && completeMesh.GetPoints().front()->m_X[2] == 3 &&
          completeMesh.GetCells(MET_LINE_CELL).front()->m_PointsId[1] == 6 &&
          completeMesh.GetCellLinks().front()->m_Links.back() == 9,
        "Read ASCII mesh");

  const std::string contour = "ObjectType = Contour\nNDims = 2\nClosed = 0\n"
                              "ControlPointDim = id x y xp yp v1 v2 r g b a\nNControlPoints = ";
  const std::string interpolated = "1\nControlPoints = \n1 2 3 4 5 6 7 8 9 10 11 \nInterpolation = MET_EXPLICIT\n"
                                   "InterpolatedPointDim = id x y r g b a\nNInterpolatedPoints = ";
  TestCounts<MetaContour>("contour NControlPoints", contour, "\nControlPoints = \n1 2 3 4 5 6 7 8 9 10 11\n");
  TestCounts<MetaContour>(
    "contour NInterpolatedPoints", contour + interpolated, "\nInterpolatedPoints = \n1 2 3 4 5 6 7\n");
  MetaContour completeContour;
  Check(ReadText(completeContour, contour + interpolated + "1\nInterpolatedPoints = \n1 2 3 4 5 6 7\n") &&
          completeContour.GetControlPoints().front()->m_X[1] == 3 &&
          completeContour.GetInterpolatedPoints().front()->m_Color[3] == 7,
        "Read ASCII contour");
}

void
TestASCIIImageROI()
{
  // Two channels per pixel, 4x3 pixels; every value has a different width.
  std::string  text = "ObjectType = Image\nNDims = 2\nDimSize = 4 3\nBinaryData = False\nElementNumberOfChannels = 2\n"
                      "ElementType = MET_FLOAT\nElementDataFile = LOCAL\n";
  const size_t header = text.size();
  for (int i = 0; i < 24; ++i)
  {
    text += std::to_string(i * i) + (i % 8 == 7 ? "\n" : " ");
  }
  const char * const fileName = "testMeta16_text.meta";
  std::ofstream(fileName, std::ios::binary) << text;

  const struct
  {
    int          indexMin[2];
    int          indexMax[2];
    unsigned int subSampling;
  } regions[] = { { { 0, 0 }, { 3, 2 }, 1 }, { { 0, 0 }, { 0, 0 }, 1 }, { { 1, 1 }, { 2, 2 }, 1 },
                  { { 0, 1 }, { 3, 1 }, 1 }, { { 0, 0 }, { 1, 1 }, 2 } };
  for (const auto & region : regions)
  {
    int       indexMin[2] = { region.indexMin[0], region.indexMin[1] };
    int       indexMax[2] = { region.indexMax[0], region.indexMax[1] };
    // The caller's buffer holds the region and nothing more.
    const int          pixels = (indexMax[0] - indexMin[0] + 1) * (indexMax[1] - indexMin[1] + 1);
    std::vector<float> buffer(static_cast<size_t>(2 * pixels));
    MetaImage          roi;
    bool               ok = roi.ReadROI(indexMin, indexMax, fileName, true, buffer.data(), region.subSampling);
    size_t    element = 0;
    const int step = static_cast<int>(region.subSampling);
    for (int y = region.indexMin[1]; y <= region.indexMax[1]; ++y)
    {
      for (int x = region.indexMin[0]; x <= region.indexMax[0]; ++x)
      {
        for (int c = 0; ok && c < 2; ++c)
        {
          const int value = (y * step * 4 + x * step) * 2 + c;
          ok = buffer[element++] == static_cast<float>(value * value);
        }
      }
    }
    Check(ok, "Read ROI of ASCII image from " + std::to_string(region.indexMin[0]) + ',' + std::to_string(region.indexMin[1]));
  }

  std::ofstream("testMeta16_ascii.meta", std::ios::binary)
    << "ObjectType = Image\nNDims = 2\nDimSize = 4 4\nBinaryData = True\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n123";
  int       subMin[2] = { 0, 0 };
  int       subMax[2] = { 1, 1 };
  MetaImage subsampled;
  Check(!subsampled.ReadROI(subMin, subMax, "testMeta16_ascii.meta", true, nullptr, 2),
        "Reject subsampled ROI of truncated binary image");

  for (const char * const data : { "LOCAL\n0123456789abcdef", "testMeta16_roi%d.raw 1 7 2\n", "LIST\ntestMeta16_roi1.raw\n" })
  {
    std::ofstream("testMeta16_ascii.meta", std::ios::binary)
      << "ObjectType = Image\nNDims = 3\nDimSize = 2 2 1\nElementType = MET_UCHAR\nElementDataFile = " << data;
    int       largeMin[3] = { 0, 0, 0 };
    int       largeMax[3] = { 1, 1, 3 };
    MetaImage large;
    Check(!large.ReadROI(largeMin, largeMax, "testMeta16_ascii.meta"), std::string("Reject ROI larger than the image: ") + data);
  }

  int       outsideMin[2] = { 0, 0 };
  int       outsideMax[2] = { 4, 2 };
  MetaImage outside;
  Check(!outside.ReadROI(outsideMin, outsideMax, fileName), "Reject ROI outside the ASCII image");
  int       emptyMax[2] = { 3, 2 };
  MetaImage empty;
  std::ofstream("testMeta16_ascii.meta", std::ios::binary) << "ObjectType = Image\nNDims = 2\nDimSize = 0 0\nBinaryData = False\n"
                                                              "ElementType = MET_FLOAT\nElementDataFile = LOCAL\n1 2 3 4\n";
  Check(!empty.ReadROI(outsideMin, emptyMax, "testMeta16_ascii.meta"), "Reject ROI of an empty ASCII image");

  std::ofstream(fileName, std::ios::binary) << text.substr(0, header + 10);
  int       indexMin[2] = { 0, 0 };
  int       indexMax[2] = { 3, 2 };
  MetaImage truncated;
  Check(!truncated.ReadROI(indexMin, indexMax, fileName), "Reject ROI of truncated ASCII image");
}

void
RemoveFiles()
{
  const std::string directory = "testMeta16_2%concentration";
  for (const char * const name : { "single.mhd", "single.raw", "single.zraw", "sliced.mhd", "slice001.raw", "slice002.raw",
                                   "slice001.zraw", "slice002.zraw" })
  {
    std::remove((directory + '/' + name).c_str());
  }
#if defined(_WIN32)
  _rmdir(directory.c_str());
#else
  rmdir(directory.c_str());
#endif
  for (const char * const name :
       { "utf8.mha", "malformed.mha", "slices.mhd", "slice001.raw", "slice002.raw", "slicerange.mhd", "far.mhd", "far0.raw", "roi.mhd", "roi1.raw",
         "roi3.raw", "roi5.raw", "roi7.raw",
         "far2000000000.raw", "far-294967296.raw", "longstrings.mha", "longform.meta", "longpointdim.tre", "longkey.mha", "shortcompressed.mha",
         "text.meta", "ascii.meta", "points.meta", "tube.meta", "graph.meta", "transform.tfm" })
  {
    std::remove((std::string("testMeta16_") + name).c_str());
  }
}

} // namespace

int
main(int, char *[])
{
  TestUtf8FieldValues();
  TestPercentInDirectory();
  TestMalformedHeaders();
  TestLongStringFields();
  TestLongDTIPointDim();
  TestLongUnknownKey();
  TestPointDimColumns();
  TestFixedSizeMembers();
  TestPointElementTypes();
  TestMeshAndContourCounts();
  TestImpossibleImageSizes();
  TestSliceRanges();
  TestSlicesInROI();
  TestShortCompressedData();
  TestTransformParameters();
  TestTruncatedASCII();
  TestASCIIImageROI();
  RemoveFiles();
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
